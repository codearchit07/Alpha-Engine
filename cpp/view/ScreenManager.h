#pragma once
#include "Layout.h"
#include "ScrollView.h"
#include "../core/Anim.h"
#include "../core/DirtyFlag.h"
#include "../core/Batch.h"
#include "core/UIRenderer.h"
#include <algorithm>
#include <vector>
#include <string>
#include <functional>

#include <android/log.h>

#undef TAG
#define TAG "ScreenManager"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)

// ── Screen ────────────────────────────────────────────────────────────────────
struct Screen : public Layout {
    std::string           name;
    std::function<void()> onEnter;
    std::function<void()> onExit;
    bool                  modal   = false;   // an overlay screen that swallows every touch while it is visible (alpha:modal)

    void draw() override { if(visible) Layout::draw(); }
};

// ── ScreenManager ─────────────────────────────────────────────────────────────
class ScreenManager {
public:
    static ScreenManager& get() { static ScreenManager inst; return inst; }

    float screenW = 0, screenH = 0;

    void add(Screen* s) { screens.push_back(s); }
    // An overlay screen is not on the stack: it is drawn above whatever screen is on top (and above the views of that screen), in the order added,
    // and it gets the touches first. It is still findable by GetUI. Show / hide it with its `visible`.
    void addOverlay(Screen* s) { screens.push_back(s); overlays.push_back(s); }
    // Forget a screen completely (registry AND stack): a canvas that is being destroyed must not stay reachable.
    void remove(Screen* s) {
        screens.erase(std::remove(screens.begin(), screens.end(), s), screens.end());
        stack.erase(std::remove(stack.begin(), stack.end(), s), stack.end());
        overlays.erase(std::remove(overlays.begin(), overlays.end(), s), overlays.end());
    }
    void push(Screen* s);
    void push(const std::string& name);
    void pop();
    void replace(Screen* s);

    Screen* current() const { return stack.empty() ? nullptr : stack.back(); }
    bool    canPop()  const { return stack.size() > 1; }

    // ── Global view lookup ────────────────────────────────────────────────
    // Searches the entire current screen's view tree for a view with the
    // given id.  Returns nullptr if not found or no screen is active.
    // Example:
    //   auto* bar = (CustomView*)SCREENS.findViewById("hpBar");
    //   if (bar) bar->setProperty("hp", 80.f);
    View* findViewById(const std::string& searchId) const {
        Screen* s = current();
        if (!s) return nullptr;
        return _findInLayout(s, searchId);
    }

    // Called from draw() automatically; also callable externally if needed
    // Like findViewById but also searches screens that are registered but not on top (the lobby
    // while the home HUD shows, etc.) — what scripts' GetUI<T>("id") uses. Current screen wins.
    View* findViewByIdAnywhere(const std::string& searchId) const {
        if (View* v = findViewById(searchId)) return v;
        for (Screen* s : screens) if (s) if (View* v = _findInLayout(s, searchId)) return v;
        return nullptr;
    }


    void draw();
    bool onTouch    (float x, float y);
    void onTouchUp  (float x, float y);
    void onTouchMove(float x, float y);

private:
    std::vector<Screen*> screens;
    std::vector<Screen*> stack;
    std::vector<Screen*> overlays;           // drawn after the stack, touched before it
    std::vector<View*>   overlayViews;       // the overlay VIEWS of the last drawn frame (the ones that get the touches first)
    View*                touchOwner = nullptr;   // an overlay view / screen that took the DOWN: it gets the move and the up as well



    // Recursive depth-first search through a Layout's children.
    static View* _findInLayout(Layout* layout, const std::string& searchId) {
        if (!layout) return nullptr;
        // Check the layout itself
        if (layout->id == searchId) return layout;
        // Check each child
        for (View* v : layout->children) {
            if (!v) continue;
            if (v->id == searchId) return v;
            // Recurse into nested Layouts
            if (auto* child = dynamic_cast<Layout*>(v)) {
                View* found = _findInLayout(child, searchId);
                if (found) return found;
            } else if (auto* sv = dynamic_cast<ScrollView*>(v)) {
                // a ScrollView keeps its children in `content` (not in `children`)
                View* found = _findInLayout(&sv->content, searchId);
                if (found) return found;
            }
        }
        return nullptr;
    }
};

#define SCREENS ScreenManager::get()
