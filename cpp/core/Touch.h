#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// core/Touch.h — Multi-touch dispatcher
//
// Tracks up to MAX_POINTERS simultaneous fingers.  Each pointer is identified
// by Android's stable pointerId (survives re-indexing when other fingers
// lift).  For each DOWN the dispatcher records which View* claimed the event;
// subsequent MOVE and UP for that pointer go directly to that view without
// re-running hit-testing.
//
// Usage (from JNI):
//   // Single touch (backward compatible):
//   TOUCH.dispatch(0, x, y, TouchAction::DOWN);
//
//   // Multi touch (from multiTouch JNI):
//   for each pointer in MotionEvent:
//       TOUCH.dispatch(pointerId, x, y, action);
//
// The dispatcher is View-type-agnostic — it calls virtual onTouch /
// onTouchMove / onTouchUp on whatever View* the root returns.
// ─────────────────────────────────────────────────────────────────────────────

#include <array>
#include <functional>

enum class TouchAction { DOWN, MOVE, UP };

static constexpr int MAX_POINTERS = 10;

// ── TouchDispatcher ───────────────────────────────────────────────────────────
// Forward-declare View so we can store View* without including View.h here.
// (Touch.h is included BY View.h indirectly — circular include avoided.)
class View;

class TouchDispatcher {
public:
    static TouchDispatcher& get() { static TouchDispatcher inst; return inst; }

    // Root view / screen that receives all hit-testing.
    // Set this to &SCREENS or to the root Layout before dispatching.
    // The dispatcher calls root->onTouch / onTouchMove / onTouchUp.
    View* root = nullptr;

    // Dispatch a single pointer event.
    //   pointerId — Android's stable pointer ID (0 for primary finger)
    //   x, y      — screen coordinates in pixels
    //   action    — DOWN / MOVE / UP
    void dispatch(int pointerId, float x, float y, TouchAction action);

    // Convenience: dispatch all pointers from a batch in one call.
    // xs[], ys[], ids[], actions[] must all be length count.
    void dispatchBatch(const float* xs, const float* ys,
                       const int*   ids, const TouchAction* actions,
                       int count);

    // Release all active pointers (e.g. on focus loss / app pause).
    void cancelAll();

    // Returns true if any pointer is currently down.
    bool anyDown() const;

    // Set by View::onTouch() when a view consumes a DOWN event so that
    // dispatch() can store the exact leaf View* (not root) in the slot.
    // Do not call this directly — it is written by View::onTouch().
    View* _lastConsumer = nullptr;

    // Returns the position of pointer 0 (primary finger), or {0,0} if up.
    float primaryX() const { return slots[0].active ? slots[0].x : 0.f; }
    float primaryY() const { return slots[0].active ? slots[0].y : 0.f; }

private:
    TouchDispatcher() { slots.fill({}); }
    TouchDispatcher(const TouchDispatcher&) = delete;

    struct Slot {
        bool   active    = false;
        int    id        = -1;       // Android pointerId
        float  x         = 0.f;
        float  y         = 0.f;
        View*  owner     = nullptr;  // View that claimed the DOWN
    };

    std::array<Slot, MAX_POINTERS> slots;

    // Find slot by pointer id; returns nullptr if not found.
    Slot* findSlot(int id);
    // Find or allocate a free slot for a new DOWN.
    Slot* allocSlot(int id);
};

#define TOUCH TouchDispatcher::get()

// ─────────────────────────────────────────────────────────────────────────────
// Implementation (header-only for single-file convenience)
// ─────────────────────────────────────────────────────────────────────────────
#include "../view/View.h"   // needs View::onTouch / onTouchMove / onTouchUp

inline TouchDispatcher::Slot* TouchDispatcher::findSlot(int id) {
    for(auto& s : slots)
        if(s.active && s.id == id) return &s;
    return nullptr;
}

inline TouchDispatcher::Slot* TouchDispatcher::allocSlot(int id) {
    // Reuse an exact-match slot if it somehow went stale.
    for(auto& s : slots)
        if(s.id == id) { s.active = true; return &s; }
    // Find a free slot.
    for(auto& s : slots)
        if(!s.active) { s.id = id; s.active = true; return &s; }
    return nullptr;  // all 10 slots full (extremely rare)
}

inline void TouchDispatcher::dispatch(int pointerId, float x, float y,
                                       TouchAction action) {
    if(!root) return;

    switch(action) {

    case TouchAction::DOWN: {
        Slot* s = allocSlot(pointerId);
        if(!s) break;
        s->x = x;  s->y = y;
        // Hit-test against root; record the exact leaf View* that consumed DOWN.
        // _lastConsumer is written by View::onTouch() before it returns true,
        // giving us a per-pointer owner without changing any onTouch signature.
        _lastConsumer = nullptr;
        bool consumed = root->onTouch(x, y);
        s->owner = consumed ? _lastConsumer : nullptr;
        // Fallback: if somehow _lastConsumer wasn't set but consumed==true, use root.
        if(consumed && !s->owner) s->owner = root;
        break;
    }

    case TouchAction::MOVE: {
        Slot* s = findSlot(pointerId);
        if(!s) break;
        s->x = x;  s->y = y;
        if(s->owner) s->owner->onTouchMove(x, y);
        break;
    }

    case TouchAction::UP: {
        Slot* s = findSlot(pointerId);
        if(!s) break;
        s->x = x;  s->y = y;
        if(s->owner) s->owner->onTouchUp(x, y);
        s->active = false;
        s->owner  = nullptr;
        break;
    }
    }
}

inline void TouchDispatcher::dispatchBatch(const float* xs, const float* ys,
                                            const int*   ids,
                                            const TouchAction* actions,
                                            int count) {
    for(int i = 0; i < count; i++)
        dispatch(ids[i], xs[i], ys[i], actions[i]);
}

inline void TouchDispatcher::cancelAll() {
    for(auto& s : slots) {
        if(s.active && s.owner)
            s.owner->onTouchUp(s.x, s.y);
        s.active = false;
        s.owner  = nullptr;
    }
}

inline bool TouchDispatcher::anyDown() const {
    for(const auto& s : slots)
        if(s.active) return true;
    return false;
}
