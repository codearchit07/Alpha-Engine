#include "ScreenManager.h"
#include <algorithm>

// <Android/log.h> for log purpose remove it if not !

// Screens change instantly: no slide, no fade. The screen on top of the stack is the only one visible.
void ScreenManager::push(Screen* s) {
    if(!s) return;
    if(!stack.empty()) stack.back()->visible = false;
    stack.push_back(s);
    s->visible = true;
    if(s->onEnter) s->onEnter();
    MARK_DIRTY;
}

void ScreenManager::push(const std::string& name) {
    for(Screen* s : screens)
        if(s && s->name == name) { push(s); return; }
}

void ScreenManager::pop() {
    if(stack.size() <= 1) return;
    Screen* top = stack.back();
    if(top->onExit) top->onExit();
    top->visible = false;
    stack.pop_back();
    stack.back()->visible = true;
    MARK_DIRTY;
}

void ScreenManager::replace(Screen* s) {
    if(!s) return;
    for(Screen* old : stack) if(old) old->visible = false;
    stack.clear();
    stack.push_back(s);
    s->visible = true;
    if(s->onEnter) s->onEnter();
    MARK_DIRTY;
}

void ScreenManager::draw() {
    // Each screen is flushed as its own GL pass, so the global layer sort never interleaves the quads of two screens.
    UIOverlay::queue().clear();

    if(!stack.empty()) {
        stack.back()->draw();
        gBatch.flush();
    }

    // ── Overlays: the overlay screens, then the overlay views, each as its own pass on top of everything above ──
    for(Screen* o : overlays) if(o && o->visible) { o->draw(); gBatch.flush(); }
    overlayViews.clear();
    if(!UIOverlay::queue().empty()) {
        std::vector<View*> q;
        q.swap(UIOverlay::queue());
        UIOverlay::drawing() = true;
        for(View* v : q) { if(v && v->visible) { v->draw(); overlayViews.push_back(v); gBatch.flush(); } }
        UIOverlay::drawing() = false;
    }
}

// Touches: overlay views first (last drawn = topmost), then the overlay screens (topmost first), then the screen on top of the stack.
bool ScreenManager::onTouch(float x, float y) {
    touchOwner = nullptr;
    for(int i = (int)overlayViews.size() - 1; i >= 0; i--) {
        View* v = overlayViews[i];
        if(v && v->visible && v->contains(x, y)) { v->onTouch(x, y); touchOwner = v; return true; }   // an overlay swallows the touches on it
    }
    for(int i = (int)overlays.size() - 1; i >= 0; i--) {
        Screen* o = overlays[i];
        if(!o || !o->visible) continue;
        if(o->onTouch(x, y)) { touchOwner = o; return true; }
        if(o->modal)         { touchOwner = o; return true; }
    }
    if(stack.empty()) return false;
    Screen* s = stack.back();
    return s->onTouch(x, y);
}

void ScreenManager::onTouchUp(float x, float y) {
    if(touchOwner) { View* o = touchOwner; touchOwner = nullptr; o->onTouchUp(x, y); return; }
    if(stack.empty()) return;
    Screen* s = stack.back();
    s->onTouchUp(x, y);
}

void ScreenManager::onTouchMove(float x, float y) {
    if(touchOwner) { touchOwner->onTouchMove(x, y); return; }
    if(stack.empty()) return;
    Screen* s = stack.back();
    s->onTouchMove(x, y);
}
