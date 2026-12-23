#include "Runtime/SceneUi.h"
#include "view/XmlInflater.h"
#include "view/ImageView.h"
#include "view/ScreenManager.h"
#include "world/World.h"
#include "world/SceneHooks.h"
#include "Runtime/ScriptComponent.h"
#include "Runtime/ScriptBridge.h"
#include "io/FileSystem.h"
#include "foundation/Log.h"
#include "core/UIRenderer.h"      // gScreenW / gScreenH
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#undef TAG
#define TAG "SceneUi"

namespace {

struct Canvas {
    Screen screen;
    std::vector<std::unique_ptr<View>> arena;     // the views the XML created; the Screen only holds raw pointers
    bool registered = false;
    bool persistent = false;                      // survives unloadAll() (a Single scene load): the loading screen
    std::vector<View*> scriptViews;               // views that carry scripts (detached before the views are destroyed)
    bool world = false;                           // anchored to a node, not a screen on the stack
    int  nodeId = -1;
    float lastSx = -1e9f, lastSy = -1e9f;         // last laid-out anchor: re-layout only when it moved
};

std::mutex gQueueMx;
std::vector<TDWorld::SceneUiRef> gQueue;
bool gUnloadPending = false;                                  // guarded by gQueueMx; handled first thing in pump()
std::map<std::string, std::unique_ptr<Canvas>> gCanvases;   // GL thread only
std::vector<std::pair<View*, std::string>> gStyles;          // Button.SetStyle("x.xml") requests from scripts, applied by pump() on the GL thread; guarded by gQueueMx
std::vector<std::pair<ImageView*, std::string>> gImages;     // ImageView.SetImage requests from scripts (sim thread), applied by pump() on the GL thread; guarded by gQueueMx

// Reads an image asset into an ImageView (creates a GL texture: GL thread only).
bool loadImageAsset(ImageView& iv, const std::string& path) {
    AAsset* asset = FileSystem::openAsset(path.c_str());
    if (!asset) return false;
    const size_t sz = AAsset_getLength(asset);
    std::vector<unsigned char> buf(sz);
    AAsset_read(asset, buf.data(), sz);
    AAsset_close(asset);
    return iv.loadFromMemory(buf.data(), (int)sz);
}

bool readText(const std::string& path, std::string& out) {
    AAsset* a = FileSystem::openAsset(path.c_str());
    if (!a) return false;
    const int sz = (int)AAsset_getLength(a);
    out.resize(sz > 0 ? sz : 0);
    if (sz > 0) AAsset_read(a, &out[0], sz);
    AAsset_close(a);
    return true;
}

// Scripts attached to a canvas' views go before the views do (a script must never point at a destroyed view).
void dropViewScripts(Canvas& c) {
    for (View* v : c.scriptViews) ScriptSystem::DetachAll(v);
    c.scriptViews.clear();
}

// Runs under SimLock (a click is dispatched from the touch path, which holds it).
std::function<void()> clickFor(int nodeId, const std::string& nodeName, const std::string& handler, View* view) {
    return [nodeId, nodeName, handler, view]() {
        // the scripts that sit ON the view answer first (<Button onClick="OnFire"><Script .../></Button>); `view` owns this callback, so it is alive
        bool own = false;
        if (view) for (TDWorld::ScriptComponent* sc : view->GetScriptComponents()) if (sc->SendMessage(handler.c_str())) own = true;
        if (own) return;
        Node3D* n = TDWorld::findNodeById(nodeId);
        const std::vector<TDWorld::ScriptComponent*> comps = n ? n->GetScriptComponents() : std::vector<TDWorld::ScriptComponent*>();
        if (comps.empty()) { LOGW("onClick '%s': UI node '%s' has no scripts", handler.c_str(), nodeName.c_str()); return; }
        bool ran = false;
        for (TDWorld::ScriptComponent* sc : comps) if (sc->SendMessage(handler.c_str())) ran = true;
        if (!ran) LOGW("onClick '%s': no script on '%s' defines a zero-argument method of that name", handler.c_str(), nodeName.c_str());
    };
}

} // namespace

namespace SceneUi {

void enqueue() {
    std::vector<TDWorld::SceneUiRef> refs;
    TDWorld::drainSceneUi(refs);
    if (refs.empty()) return;
    std::lock_guard<std::mutex> g(gQueueMx);
    for (auto& r : refs) gQueue.push_back(std::move(r));
}

void unloadAll() {
    std::lock_guard<std::mutex> g(gQueueMx);
    gQueue.clear();                  // refs of the old scene (their node ids will mean other nodes in the next scene)
    gImages.clear();                 // their views are about to be destroyed
    gStyles.clear();
    gUnloadPending = true;
}

void setImage(ImageView* view, const std::string& path) {
    if (!view) return;
    std::lock_guard<std::mutex> g(gQueueMx);
    for (auto& r : gImages) if (r.first == view) { r.second = path; return; }   // the newest request of a view wins
    gImages.emplace_back(view, path);
}

void setStyle(View* view, const std::string& styleFile) {
    if (!view) return;
    std::lock_guard<std::mutex> g(gQueueMx);
    for (auto& r : gStyles) if (r.first == view) { r.second = styleFile; return; }
    gStyles.emplace_back(view, styleFile);
}

void pump() {
    std::vector<TDWorld::SceneUiRef> todo;
    std::vector<std::pair<ImageView*, std::string>> images;
    std::vector<std::pair<View*, std::string>> styles;
    bool unload;
    { std::lock_guard<std::mutex> g(gQueueMx); unload = gUnloadPending; gUnloadPending = false; if (!unload && gQueue.empty() && gImages.empty() && gStyles.empty()) return; todo.swap(gQueue); images.swap(gImages); styles.swap(gStyles); }
    // Picture swaps of views that survive (not an unload: those views are being destroyed below).
    if (!unload) for (auto& r : styles) {
        std::string err;
        if (!XmlUI::applyStyleFile(*r.first, r.second, &err)) LOGW("SetStyle: %s", err.c_str());
    }
    if (!unload) for (auto& r : images) if (!loadImageAsset(*r.first, r.second)) LOGW("SetImage: image '%s' could not be loaded", r.second.c_str());
    if (unload) {
        // Everything in gCanvases (but the persistent canvases) belongs to the scene that was just unloaded: the new scene's refs are inflated further down, after this.
        for (auto it = gCanvases.begin(); it != gCanvases.end();) {
            if (it->second->persistent) { ++it; continue; }        // a persistent canvas (and its view scripts) stays
            dropViewScripts(*it->second);                          // scripts first; not on the stack, not findable by GetComponent
            if (it->second->registered) SCREENS.remove(&it->second->screen);
            it = gCanvases.erase(it);                              // views, handlers and the Screen go with it
        }
        MARK_DIRTY;
    }
    // NO SimLock here: onRender() (our only caller) already holds it, and the lock is not recursive. Taking it again froze the GL thread
    // (RenderWatchdog 'Frame stall') the first time a <UI> canvas was queued.
    for (const TDWorld::SceneUiRef& r : todo) {
        std::string xml;
        if (!r.inlineXml.empty()) xml = r.inlineXml;                 // views written inside the scene file
        else if (r.canvas.empty()) { LOGW("<UI> node '%s' names no canvas (alpha:ui) -- nothing to show", r.name.c_str()); continue; }
        else if (!readText(r.canvas, xml)) { LOGE("canvas '%s' of <UI> '%s' is missing", r.canvas.c_str(), r.name.c_str()); continue; }
        { auto old = gCanvases.find(r.name); if (old != gCanvases.end() && old->second->persistent) { LOGW("canvas '%s' is persistent and already loaded: not inflated again", r.name.c_str()); continue; } }
        std::unique_ptr<Canvas>& c = gCanvases[r.name];
        if (!c) { c.reset(new Canvas()); c->screen.name = r.name; }
        std::vector<std::string> warnings; std::string err;
        XmlUI::Options opt; opt.warnings = &warnings; opt.worldSpace = r.worldSpace;
        opt.imageLoader = loadImageAsset;                                      // <ImageView alpha:src="ui/x.png">
        opt.clickFactory = [&](const std::string& h, View* v) { return clickFor(r.nodeId, r.name, h, v); };
        std::vector<XmlUI::ViewScript> viewScripts; opt.scripts = &viewScripts;
        dropViewScripts(*c);                                           // the views are about to be rebuilt: their scripts must not outlive them
        if (!XmlUI::inflateInto(c->screen, c->arena, xml.data(), xml.size(), opt, err)) { LOGE("canvas '%s': XML error, %s", r.canvas.c_str(), err.c_str()); continue; }
        for (const auto& w : warnings) LOGW("canvas '%s': %s", r.canvas.c_str(), w.c_str());
        for (const XmlUI::ViewScript& vs : viewScripts) {              // <Script> under a view element: one component per script, on that view
            if (TDWorld::ScriptComponent* sc = AddScriptComponent(vs.view, vs.src)) {
                (void)sc;
                if (r.persistent) ScriptSystem::MarkPersistent(vs.view);   // the loading screen's script keeps running across scene loads
                else if (std::find(c->scriptViews.begin(), c->scriptViews.end(), vs.view) == c->scriptViews.end()) c->scriptViews.push_back(vs.view);
            } else LOGW("canvas '%s' line %d: script '%s' could not be attached to its view", r.name.c_str(), vs.line, vs.src.c_str());
        }
        if (r.worldSpace) { c->world = true; c->nodeId = r.nodeId; c->lastSx = c->lastSy = -1e9f; MARK_DIRTY; continue; }   // never on the screen stack
        c->persistent = r.persistent;
        if (!c->registered) { if (r.overlay) SCREENS.addOverlay(&c->screen); else SCREENS.add(&c->screen); c->registered = true; }
        if (r.show && !r.overlay) SCREENS.push(r.name);                         // <Canvas alpha:show="true">
        MARK_DIRTY;
        LOGI("canvas '%s' registered as screen '%s' (%d views)", r.canvas.c_str(), r.name.c_str(), (int)c->arena.size());
    }
}

void onResize(float w, float h) {
    for (auto& kv : gCanvases) {
        Canvas& c = *kv.second;
        if (c.world) continue;                                   // world canvases are re-projected every frame
        c.screen.w = w; c.screen.h = h;
        c.screen.layout();
    }
    MARK_DIRTY;
}

void drawWorld() {
    for (auto& kv : gCanvases) {
        Canvas& c = *kv.second;
        if (!c.world) continue;
        Node3D* n = TDWorld::findNodeById(c.nodeId);
        if (!n || !TDWorld::isNodeActive(n)) continue;
        const TDWorld::Vector3 p = n->GetWorldPosition3D();          // the canvas node IS a child of its 3D node: its world position includes the parent
        float sx, sy;
        if (!TDWorld::worldToScreen(p.x, p.y, p.z, gScreenW, gScreenH, sx, sy)) continue;   // behind the camera
        if (std::fabs(sx - c.lastSx) > 0.5f || std::fabs(sy - c.lastSy) > 0.5f) {
            c.screen.x = sx - c.screen.w * 0.5f;
            c.screen.y = sy - c.screen.h * 0.5f;
            c.screen.layout(); c.lastSx = sx; c.lastSy = sy;
        }
        c.screen.draw();
    }
}

bool onTouch(float x, float y) {
    for (auto& kv : gCanvases) { Canvas& c = *kv.second; if (c.world && c.lastSx > -1e8f && c.screen.visible && c.screen.onTouch(x, y)) return true; }
    return false;
}
void onTouchUp(float x, float y) {
    for (auto& kv : gCanvases) { Canvas& c = *kv.second; if (c.world && c.lastSx > -1e8f) c.screen.onTouchUp(x, y); }
}

} // namespace SceneUi
