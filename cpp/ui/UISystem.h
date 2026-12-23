#pragma once
#include "UILayer.h"
#include "UIUnit.h"
#include "Panel.h"
#include "../view/Button.h"
#include "../view/TextView.h"
#include "../view/ImageView.h"
#include "../view/ProgressBar.h"
#include "../view/Switch.h"
#include "../view/Checkbox.h"
#include "../view/Slider.h"
#include "../view/ScrollView.h"
#include "render/Renderer3D.h"
#include "core/UIRenderer.h"

#include <functional>
#include <unordered_map>
#include <string>
#include <memory>
#include <vector>
#include <algorithm>
#include <android/log.h>

// ── UISystem ──────────────────────────────────────────────────────────────────
// Unity-style layered UI manager.
//
// Layers (drawn in order, all on top of the 3D scene):
//   Layer 1 — HUD       (health bars, minimap)
//   Layer 2 — Game UI   (menus, dialogs, inventory)
//   Layer 3 — Overlay   (loading, toasts, cutscenes)
//   Layer 4 — Debug UI  (FPS, dev tools)
//
// Factory API:
//   auto* btn = UI::createButton(LayerID::GAME_UI);
//   btn->setText("Play")->setSize(220,80)->setPosition(100,200)->setOnClick(cb);
//
// ID registry:
//   btn->setId("playButton");
//   UI::getViewById("playButton")->setVisible(false);
//
// Render pipeline:
//   UI::renderFrame(dt)
//    ├─ Renderer3D::render()       ← 3D scene (depth on)
//    ├─ beginFrame()               ← clear depth, set 2D state
//    ├─ UILayer[1].draw()          ← HUD
//    ├─ UILayer[2].draw()          ← Game UI
//    ├─ UILayer[3].draw()          ← Overlay
//    ├─ UILayer[4].draw()          ← Debug
//    └─ endFrame() / flush batch
// ─────────────────────────────────────────────────────────────────────────────

class UISystem {
public:
    static UISystem& get() { static UISystem inst; return inst; }

    // ── Init ──────────────────────────────────────────────────────
    void init(float screenW, float screenH) {
        sw = screenW; sh = screenH;
        // Create built-in layers
        getOrCreateLayer(LayerID::HUD,     "HUD");
        getOrCreateLayer(LayerID::GAME_UI, "GameUI");
        getOrCreateLayer(LayerID::OVERLAY, "Overlay");
        getOrCreateLayer(LayerID::DEBUG,   "Debug");
    }

    void resize(float screenW, float screenH) {
        sw = screenW; sh = screenH;
    }

    // ── Layer access ──────────────────────────────────────────────
    UILayer* getLayer(int layerId) {
        auto it = layers.find(layerId);
        return it != layers.end() ? it->second.get() : nullptr;
    }
    UILayer* getOrCreateLayer(int id, const std::string& name) {
        auto it = layers.find(id);
        if(it != layers.end()) return it->second.get();
        auto l = std::make_unique<UILayer>(id, name);
        UILayer* raw = l.get();
        layers[id] = std::move(l);
        // Keep sorted order
        layerOrder.push_back(id);
        std::sort(layerOrder.begin(), layerOrder.end());
        return raw;
    }

    UILayer* hud()    { return getLayer(LayerID::HUD);     }
    UILayer* gameUI() { return getLayer(LayerID::GAME_UI); }
    UILayer* overlay(){ return getLayer(LayerID::OVERLAY); }
    UILayer* debug()  { return getLayer(LayerID::DEBUG);   }

    // ── ID Registry ───────────────────────────────────────────────
    // Register a view by ID.  setId() does NOT auto-register —
    // you must explicitly register with registerView() or use createXxx().
    void registerView(View* v) {
        if(v && !v->id.empty())
            idRegistry[v->id] = v;
    }
    void unregisterView(const std::string& id) {
        idRegistry.erase(id);
    }

    // Find any view across all layers by string ID.
    // Returns nullptr if not found.
    // O(1) lookup via unordered_map.
    View* getViewById(const std::string& id) {
        auto it = idRegistry.find(id);
        return it != idRegistry.end() ? it->second : nullptr;
    }

    // Typed convenience
    template<typename T>
    T* getById(const std::string& id) {
        return dynamic_cast<T*>(getViewById(id));
    }

    // ── Factory methods ───────────────────────────────────────────
    // All factory methods:
    //   1. Allocate the view (UISystem owns the memory)
    //   2. Add it to the specified layer
    //   3. Register it in the ID registry if an id is provided
    //   4. Return a raw pointer for fluent configuration

    Button* createButton(int layerId = LayerID::GAME_UI,
                         const std::string& id = "") {
        return create<Button>(layerId, id);
    }

    TextView* createText(int layerId = LayerID::GAME_UI,
                         const std::string& id = "") {
        return create<TextView>(layerId, id);
    }

    ImageView* createImage(int layerId = LayerID::GAME_UI,
                           const std::string& id = "") {
        return create<ImageView>(layerId, id);
    }

    Panel* createPanel(int layerId = LayerID::GAME_UI,
                       const std::string& id = "") {
        return create<Panel>(layerId, id);
    }

    ProgressBar* createProgressBar(int layerId = LayerID::GAME_UI,
                                   const std::string& id = "") {
        return create<ProgressBar>(layerId, id);
    }

    Switch* createSwitch(int layerId = LayerID::GAME_UI,
                         const std::string& id = "") {
        return create<Switch>(layerId, id);
    }

    Checkbox* createCheckbox(int layerId = LayerID::GAME_UI,
                              const std::string& id = "") {
        return create<Checkbox>(layerId, id);
    }

    Slider* createSlider(int layerId = LayerID::GAME_UI,
                         const std::string& id = "") {
        return create<Slider>(layerId, id);
    }

    ScrollView* createScrollView(int layerId = LayerID::GAME_UI,
                                  const std::string& id = "") {
        return create<ScrollView>(layerId, id);
    }

    Layout* createContainer(int layerId = LayerID::GAME_UI,
                             const std::string& id = "") {
        return create<Layout>(layerId, id);
    }

    // Add an externally-owned view (no memory ownership)
    void addView(View* v, int layerId = LayerID::GAME_UI) {
        UILayer* layer = getOrCreateLayer(layerId, "");
        if(layer) {
            layer->add(v);
            if(v && !v->id.empty()) idRegistry[v->id] = v;
        }
    }

    void removeView(View* v) {
        for(auto& [id, layer] : layers) layer->remove(v);
        if(v && !v->id.empty()) unregisterView(v->id);
    }

    // ── Render pipeline ───────────────────────────────────────────
    // Call this from your JNI render() function instead of calling
    // beginFrame/SCREENS.draw/endFrame manually.
    //
    //  1. 3D scene     (Renderer3D — depth test on)
    //  2. UI layers    (Batch — depth test off, orthographic)
    //  3. Flush batch
    void renderFrame(float dt) {
        // ── 3D pass ───────────────────────────────────────────────
        RENDERER3D.render(sw, sh);

        // ── 2D UI pass ────────────────────────────────────────────
        // beginFrame clears color + resets batch.
        // 3D depth buffer is NOT cleared here — UI ignores it via
        // Renderer3D::endScene() which disables GL_DEPTH_TEST.
        glClear(GL_COLOR_BUFFER_BIT);
        gBatch.begin();

        for(int id : layerOrder) {
            auto it = layers.find(id);
            if(it != layers.end()) it->second->draw();
        }

        gBatch.flush();
    }

    // ── Update ────────────────────────────────────────────────────
    // Call every frame (drives long-press timers, layer updates)
    void update(float dt) {
        for(int id : layerOrder) {
            auto it = layers.find(id);
            if(it != layers.end()) it->second->update(dt);
        }
    }

    // ── Touch dispatch ────────────────────────────────────────────
    // Dispatch through layers in reverse order (topmost first).
    bool onTouch(float x, float y) {
        for(int i=(int)layerOrder.size()-1; i>=0; i--) {
            UILayer* l = getLayer(layerOrder[i]);
            if(l && l->visible && l->onTouch(x,y)) return true;
        }
        return false;
    }
    void onTouchUp(float x, float y) {
        for(int id : layerOrder) {
            UILayer* l = getLayer(id);
            if(l) l->onTouchUp(x,y);
        }
    }
    void onTouchMove(float x, float y) {
        for(int id : layerOrder) {
            UILayer* l = getLayer(id);
            if(l) l->onTouchMove(x,y);
        }
    }

    // ── Debug ─────────────────────────────────────────────────────
    void logStats() {
        __android_log_print(ANDROID_LOG_INFO, "UISystem",
            "UISystem: %d layers, %d registered IDs",
            (int)layers.size(), (int)idRegistry.size());
    }

    float sw = 1080, sh = 1920;

private:
    UISystem() = default;
    UISystem(const UISystem&) = delete;

    std::unordered_map<int, std::unique_ptr<UILayer>> layers;
    std::vector<int>                                   layerOrder;
    std::unordered_map<std::string, View*>             idRegistry;

    // Owning pool of all factory-created views
    std::vector<std::unique_ptr<View>> pool;

    template<typename T>
    T* create(int layerId, const std::string& id) {
        auto ptr  = std::make_unique<T>();
        T*   raw  = ptr.get();
        if(!id.empty()) {
            raw->setId(id);
            idRegistry[id] = raw;
        }
        pool.push_back(std::move(ptr));
        UILayer* layer = getOrCreateLayer(layerId, "layer_" + std::to_string(layerId));
        if(layer) layer->add(raw);
        return raw;
    }
};

// UI: the Alpha Unit facade (class UI, see ui/UIUnit.h) AND the UISystem object.
// A variable may hide a class of the same name; the name before "::" only looks up
// types/namespaces, so  UI::ScaleToScreen(true)  finds the class and  UI.onTouch(x,y)
// finds this object.
inline UISystem& UI = UISystem::get();
