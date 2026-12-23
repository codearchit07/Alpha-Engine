#pragma once
#include "../view/View.h"
#include "../view/Layout.h"
#include <vector>
#include <string>
#include <memory>

// ── Layer IDs (Unity-style) ────────────────────────────────────────────────────
// Layer 0 = 3D world (drawn by Renderer3D, not UISystem)
// Layers 1-4 are UI layers drawn in order on top of the 3D scene.
namespace LayerID {
    static constexpr int WORLD   = 0;   // 3D — NOT a UI layer
    static constexpr int HUD     = 1;   // Health bars, minimap, in-world labels
    static constexpr int GAME_UI = 2;   // Menus, inventory, dialogs
    static constexpr int OVERLAY = 3;   // Loading screens, cutscene bars, toasts
    static constexpr int DEBUG   = 4;   // FPS counter, hit-boxes, dev tools
}

// ── UILayer ────────────────────────────────────────────────────────────────────
// A named, ordered collection of views.  Layers are drawn lowest → highest.
// Each layer can be hidden/shown independently without destroying its views.
//
// Batch layer bands (each 1000 wide so View::layer 0-499 + drag-boost 500 fit):
//   HUD     → batch layer 1000 – 1999
//   GAME_UI → batch layer 2000 – 2999
//   OVERLAY → batch layer 3000 – 3999
//   DEBUG   → batch layer 4000 – 4999
//   Toast   → 5000+ (outside the UILayer system)
//
// batchBase is injected into every view before draw() so that all quads
// submitted by that view automatically land in the correct band, guaranteeing
// HUD never overlaps GAME_UI regardless of each view's local layer value.
// ─────────────────────────────────────────────────────────────────────────────
static constexpr int UI_LAYER_BAND = 1000;

class UILayer {
public:
    int         id;
    std::string name;
    bool        visible  = true;
    float       alpha    = 1.f;
    int         batchBase;   // = id * UI_LAYER_BAND; injected into views on draw

    explicit UILayer(int id, const std::string& name)
        : id(id), name(name), batchBase(id * UI_LAYER_BAND) {}

    // ── View management ───────────────────────────────────────────
    void add(View* v)    { if(v) views.push_back(v); }
    void remove(View* v) {
        views.erase(std::remove(views.begin(), views.end(), v), views.end());
    }
    void clear()         { views.clear(); }

    // Ownership-taking variant (UILayer owns the memory)
    template<typename T, typename... Args>
    T* create(Args&&... args) {
        auto ptr = std::make_unique<T>(std::forward<Args>(args)...);
        T* raw   = ptr.get();
        owned.push_back(std::move(ptr));
        views.push_back(raw);
        return raw;
    }

    // ── Render ────────────────────────────────────────────────────
    void draw() {
        if(!visible) return;
        for(View* v : views) {
            if(v && v->visible) {
                // Inject the UILayer batch band so every quad this view (and
                // its children, via Layout/ScrollView propagation) submits
                // lands in the correct batch-layer band.
                v->uiLayerBase = batchBase;
                v->draw();
            }
        }
    }

    // ── Touch dispatch (returns true if consumed) ─────────────────
    bool onTouch(float x, float y) {
        if(!visible) return false;
        for(int i=(int)views.size()-1; i>=0; i--)
            if(views[i] && views[i]->visible)
                if(views[i]->onTouch(x,y)) return true;
        return false;
    }
    void onTouchUp(float x, float y) {
        for(View* v : views) if(v) v->onTouchUp(x,y);
    }
    void onTouchMove(float x, float y) {
        for(View* v : views) if(v) v->onTouchMove(x,y);
    }

    // ── Update (long-press timers etc.) ───────────────────────────
    void update(float dt) {
        for(View* v : views) if(v) v->update(dt);
    }

    // ── Visibility helpers ────────────────────────────────────────
    void show() { visible = true;  MARK_DIRTY; }
    void hide() { visible = false; MARK_DIRTY; }
    void toggle(){ visible=!visible; MARK_DIRTY; }

    const std::vector<View*>& getViews() const { return views; }

private:
    std::vector<View*>                   views;  // non-owning
    std::vector<std::unique_ptr<View>>   owned;  // owning (created via create<T>())
};
