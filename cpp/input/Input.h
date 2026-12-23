#pragma once
// input/Input.h  --  keyboard + multi-touch + gesture state for scripts and native code (ENGINE_CONTRACT.md, module Input).
//
// Pure C++17, no Android / GL / engine includes. Fed by the JNI layer (app/AndroidEntry.cpp), read by Runtime/InputBindings.cpp.
// THREADING: no internal locking. Writers (JNI) and readers (scripts) both hold SimLock, exactly like the existing touch path.
// FRAME MODEL: events accumulate between sim ticks; the sim tick calls endFrame() after LateUpdate. "Pressed/Released/Began/Ended this
// frame" queries are valid from the event until that endFrame().
// Android key codes are used as-is (KEYCODE_*). Touch time is in milliseconds (MotionEvent.getEventTime()).
#include <cstdint>
#include <cstddef>

namespace AlphaInput {

constexpr int kMaxTouches   = 10;
constexpr int kMaxKeyCodes  = 512;
constexpr int kMaxGestures  = 32;

enum class TouchPhase : int { Began = 0, Moved = 1, Stationary = 2, Ended = 3, Cancelled = 4 };
enum class KeyAction  : int { Down = 0, Up = 1 };

enum class GestureType : int {
    None = 0,
    Tap = 1,          // count = 1
    DoubleTap = 2,    // count = 2
    LongPress = 3,    // fired once while the finger is still down
    Swipe = 4,        // on release: dir (0 right, 1 left, 2 up, 3 down), dx/dy total, speed px/s
    Pan = 5,          // one finger dragged past the slop: dx/dy since the previous Pan event
    PinchBegin = 6,   // two fingers down: x/y = centre
    Pinch = 7,        // scale = current distance / start distance, dscale = change since the last event
    PinchEnd = 8
};

struct Touch {
    int   id = -1;            // Android pointer id (stable while the finger is down)
    float x = 0, y = 0;       // current position, pixels
    float dx = 0, dy = 0;     // movement accumulated since the last endFrame()
    float startX = 0, startY = 0;
    float pressure = 1.f;
    int   phase = (int)TouchPhase::Ended;
    int   tapCount = 0;       // 1 or 2 when this touch ended as a tap / double tap
    double startMs = 0;
    bool  moved = false;      // went past the tap slop at some point
    bool  longFired = false;
};

struct Gesture {
    int    type = 0;
    float  x = 0, y = 0;
    float  dx = 0, dy = 0;
    float  scale = 1.f, dscale = 0.f;
    float  speed = 0.f;
    int    dir = -1;
    int    count = 0;
    int    touches = 0;
    double timeMs = 0;
};

class System {
public:
    static System& get() { static System s; return s; }

    // Thresholds are specified in dp and scaled by the screen density (core/Dp.h's DP::density).
    void configure(float density);

    // ---- feeding (JNI side) ----
    // One MotionEvent: n pointers, each with the phase it has in this event (Moved for the ones that did not change).
    void touchBatch(int n, const float* xs, const float* ys, const int* ids, const int* phases, const float* pressures, double timeMs);
    // update(): time-based gestures (long press). Call every sim tick.
    void update(double nowMs);
    // Returns true when the engine wants to swallow the key (setKeyConsumed); the Activity then must not forward it to the system.
    bool keyEvent(int action, int keyCode, int metaState, int unicode, bool repeat, double timeMs);
    void endFrame();
    void reset();                // lifecycle: pause / lost focus: releases every key and cancels every touch

    // ---- touches ----
    int          touchCount() const { return nTouch_; }      // includes touches that ended this frame
    const Touch* touchById(int id) const { int s = findSlot(id); return s >= 0 ? &touch_[s] : nullptr; }   // the live touch with this pointer id, or null
    const Touch* touch(int i) const { return (i >= 0 && i < nTouch_) ? &touch_[i] : nullptr; }
    int          activeTouchCount() const;                    // fingers currently down

    // ---- gestures (FIFO, cleared by endFrame) ----
    bool nextGesture(Gesture& out);
    int  pendingGestures() const { return gCount_ - gRead_; }

    // ---- keys ----
    bool keyDown(int k) const     { return ok(k) && down_[k]; }
    bool keyPressed(int k) const  { return ok(k) && pressed_[k]; }
    bool keyReleased(int k) const { return ok(k) && released_[k]; }
    bool anyKeyDown() const       { return downCount_ > 0; }
    int  lastKey() const          { return lastKey_; }
    int  lastUnicode() const      { return lastUnicode_; }
    int  metaState() const        { return meta_; }
    void setKeyConsumed(int k, bool on) { if (ok(k)) consumed_[k] = on; }
    static int keyCodeFromName(const char* name);              // "A", "Back", "Space", "F5", "Up" ... -> Android code, -1 if unknown

    // tunables read by tests
    float tapSlop() const { return tapSlop_; }
    double longPressMs = 500, doubleTapMs = 300, swipeMaxMs = 700;

private:
    static bool ok(int k) { return k >= 0 && k < kMaxKeyCodes; }
    int  findSlot(int id) const;
    void push(const Gesture& g);
    void pinchUpdate(double t, bool begin);
    void releaseTouch(Touch& t, bool cancelled, double timeMs);

    Touch touch_[kMaxTouches];
    int   nTouch_ = 0;

    Gesture gq_[kMaxGestures];
    int     gCount_ = 0, gRead_ = 0;

    bool    down_[kMaxKeyCodes] = {}, pressed_[kMaxKeyCodes] = {}, released_[kMaxKeyCodes] = {}, consumed_[kMaxKeyCodes] = {};
    int     downCount_ = 0, lastKey_ = -1, lastUnicode_ = 0, meta_ = 0;

    float   density_ = 1.f, tapSlop_ = 10.f, swipeMin_ = 60.f, doubleTapSlop_ = 40.f;
    // double tap memory
    double  lastTapMs_ = -1e9; float lastTapX_ = 0, lastTapY_ = 0; int lastTapCount_ = 0;
    // pinch
    bool    pinching_ = false; int pinchA_ = -1, pinchB_ = -1; float pinchD0_ = 1.f, pinchLast_ = 1.f;
    bool    panFirst_ = true;
};

} // namespace AlphaInput
