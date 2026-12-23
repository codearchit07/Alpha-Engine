#include "input/Input.h"
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cctype>

namespace AlphaInput {

void System::configure(float density) {
    density_ = density > 0.f ? density : 1.f;
    tapSlop_ = 10.f * density_;        // a tap that wobbles up to 10dp is still a tap
    swipeMin_ = 60.f * density_;
    doubleTapSlop_ = 40.f * density_;
}

int System::findSlot(int id) const {
    for (int i = 0; i < nTouch_; i++) if (touch_[i].id == id) return i;
    return -1;
}

int System::activeTouchCount() const {
    int n = 0;
    for (int i = 0; i < nTouch_; i++) {
        int p = touch_[i].phase;
        if (p != (int)TouchPhase::Ended && p != (int)TouchPhase::Cancelled) n++;
    }
    return n;
}

void System::push(const Gesture& g) {
    if (gCount_ - gRead_ >= kMaxGestures) gRead_++;          // queue full: drop the oldest
    if (gCount_ >= kMaxGestures * 2) {                         // compact
        int keep = gCount_ - gRead_;
        for (int i = 0; i < keep; i++) gq_[i] = gq_[gRead_ + i];
        gRead_ = 0; gCount_ = keep;
    }
    gq_[gCount_ % kMaxGestures] = g;
    gCount_++;
}
bool System::nextGesture(Gesture& out) {
    if (gRead_ >= gCount_) return false;
    out = gq_[gRead_ % kMaxGestures]; gRead_++; return true;
}

static float dist(float ax, float ay, float bx, float by) { float dx = ax - bx, dy = ay - by; return std::sqrt(dx * dx + dy * dy); }

void System::pinchUpdate(double t, bool begin) {
    int a = findSlot(pinchA_), b = findSlot(pinchB_);
    if (a < 0 || b < 0) return;
    const Touch &A = touch_[a], &B = touch_[b];
    float d = dist(A.x, A.y, B.x, B.y); if (d < 1.f) d = 1.f;
    Gesture g; g.timeMs = t; g.x = (A.x + B.x) * 0.5f; g.y = (A.y + B.y) * 0.5f; g.touches = 2;
    if (begin) { pinchD0_ = d; pinchLast_ = 1.f; g.type = (int)GestureType::PinchBegin; g.scale = 1.f; push(g); return; }
    float s = d / pinchD0_;
    g.type = (int)GestureType::Pinch; g.scale = s; g.dscale = s - pinchLast_; pinchLast_ = s; push(g);
}

void System::releaseTouch(Touch& t, bool cancelled, double timeMs) {
    t.phase = (int)(cancelled ? TouchPhase::Cancelled : TouchPhase::Ended);
    if (cancelled) return;
    const double held = timeMs - t.startMs;
    const float totalDx = t.x - t.startX, totalDy = t.y - t.startY;
    const float total = std::sqrt(totalDx * totalDx + totalDy * totalDy);
    const bool single = !pinching_ && activeTouchCount() <= 0;   // phase is already Ended for this one
    if (!single || t.longFired) return;
    if (!t.moved && held < longPressMs) {
        Gesture g; g.x = t.x; g.y = t.y; g.timeMs = timeMs; g.touches = 1;
        const bool dbl = (timeMs - lastTapMs_) <= doubleTapMs && dist(t.x, t.y, lastTapX_, lastTapY_) <= doubleTapSlop_ && lastTapCount_ == 1;
        g.count = dbl ? 2 : 1; g.type = (int)(dbl ? GestureType::DoubleTap : GestureType::Tap);
        t.tapCount = g.count; lastTapCount_ = g.count; lastTapMs_ = dbl ? -1e9 : timeMs; lastTapX_ = t.x; lastTapY_ = t.y;
        push(g);
    } else if (t.moved && total >= swipeMin_ && held <= swipeMaxMs) {
        Gesture g; g.type = (int)GestureType::Swipe; g.x = t.x; g.y = t.y; g.dx = totalDx; g.dy = totalDy; g.timeMs = timeMs; g.touches = 1;
        g.speed = held > 1.0 ? (float)(total / (held / 1000.0)) : 0.f;
        g.dir = std::fabs(totalDx) >= std::fabs(totalDy) ? (totalDx >= 0 ? 0 : 1) : (totalDy < 0 ? 2 : 3);   // screen y grows downward
        push(g);
    }
}

void System::touchBatch(int n, const float* xs, const float* ys, const int* ids, const int* phases, const float* pressures, double timeMs) {
    if (n <= 0) return;
    // Began first, then Moved, then Ended/Cancelled: a Down+Up in one batch still produces a tap, and an Up never precedes its own Move.
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < n; i++) {
            const int ph = phases[i];
            const int cls = (ph == (int)TouchPhase::Began) ? 0 : (ph == (int)TouchPhase::Ended || ph == (int)TouchPhase::Cancelled) ? 2 : 1;
            if (cls != pass) continue;
            int s = findSlot(ids[i]);
            if (cls == 0) {
                if (s >= 0 && touch_[s].phase != (int)TouchPhase::Ended && touch_[s].phase != (int)TouchPhase::Cancelled) continue;   // duplicate Began
                if (s < 0) {
                    if (nTouch_ >= kMaxTouches) {                      // full: recycle a finished slot, else ignore
                        int r = -1;
                        for (int k = 0; k < nTouch_; k++) if (touch_[k].phase == (int)TouchPhase::Ended || touch_[k].phase == (int)TouchPhase::Cancelled) { r = k; break; }
                        if (r < 0) continue;
                        for (int k = r; k + 1 < nTouch_; k++) touch_[k] = touch_[k + 1];
                        nTouch_--;
                    }
                    s = nTouch_++;
                }
                Touch& t = touch_[s]; t = Touch();
                t.id = ids[i]; t.x = t.startX = xs[i]; t.y = t.startY = ys[i]; t.pressure = pressures ? pressures[i] : 1.f;
                t.phase = (int)TouchPhase::Began; t.startMs = timeMs;
                panFirst_ = true;
                if (activeTouchCount() == 2 && !pinching_) {                  // second finger: switch from single-finger gestures to pinch
                    int a = -1, b = -1;
                    for (int k = 0; k < nTouch_; k++) { int p = touch_[k].phase; if (p == (int)TouchPhase::Ended || p == (int)TouchPhase::Cancelled) continue; if (a < 0) a = k; else b = k; }
                    pinchA_ = touch_[a].id; pinchB_ = touch_[b].id; pinching_ = true;
                    touch_[a].moved = touch_[b].moved = true;                 // neither is a tap any more
                    pinchUpdate(timeMs, true);
                }
            } else if (cls == 1) {
                if (s < 0) continue;
                Touch& t = touch_[s];
                if (t.phase == (int)TouchPhase::Ended || t.phase == (int)TouchPhase::Cancelled) continue;
                const float ox = t.x, oy = t.y;
                t.x = xs[i]; t.y = ys[i]; if (pressures) t.pressure = pressures[i];
                t.dx += t.x - ox; t.dy += t.y - oy;
                if (t.x != ox || t.y != oy) t.phase = (int)TouchPhase::Moved;
                if (!t.moved && dist(t.x, t.y, t.startX, t.startY) > tapSlop_) t.moved = true;
                if (pinching_ && (t.id == pinchA_ || t.id == pinchB_)) pinchUpdate(timeMs, false);
                else if (!pinching_ && t.moved && activeTouchCount() == 1) {
                    Gesture g; g.type = (int)GestureType::Pan; g.x = t.x; g.y = t.y; g.touches = 1; g.timeMs = timeMs;
                    g.dx = panFirst_ ? t.x - t.startX : t.x - ox; g.dy = panFirst_ ? t.y - t.startY : t.y - oy; panFirst_ = false;
                    push(g);
                }
            } else {
                if (s < 0) continue;
                Touch& t = touch_[s];
                if (t.phase == (int)TouchPhase::Ended || t.phase == (int)TouchPhase::Cancelled) continue;
                t.x = xs[i]; t.y = ys[i];
                const bool cancelled = ph == (int)TouchPhase::Cancelled;
                const int idEnding = t.id;
                releaseTouch(t, cancelled, timeMs);
                if (pinching_ && (idEnding == pinchA_ || idEnding == pinchB_)) {
                    Gesture g; g.type = (int)GestureType::PinchEnd; g.scale = pinchLast_; g.timeMs = timeMs; g.touches = activeTouchCount(); push(g);
                    pinching_ = false;
                }
            }
        }
    }
}

void System::update(double nowMs) {
    if (pinching_ || activeTouchCount() != 1) return;
    for (int i = 0; i < nTouch_; i++) {
        Touch& t = touch_[i];
        const int p = t.phase;
        if (p == (int)TouchPhase::Ended || p == (int)TouchPhase::Cancelled) continue;
        if (!t.moved && !t.longFired && nowMs - t.startMs >= longPressMs) {
            t.longFired = true;
            Gesture g; g.type = (int)GestureType::LongPress; g.x = t.x; g.y = t.y; g.timeMs = nowMs; g.touches = 1; push(g);
        }
    }
}

bool System::keyEvent(int action, int keyCode, int metaState, int unicode, bool repeat, double /*timeMs*/) {
    meta_ = metaState;
    if (!ok(keyCode)) return false;
    if (action == (int)KeyAction::Down) {
        if (!down_[keyCode]) { down_[keyCode] = true; pressed_[keyCode] = true; downCount_++; }
        else if (!repeat) pressed_[keyCode] = true;
        lastKey_ = keyCode; lastUnicode_ = unicode;
    } else {
        if (down_[keyCode]) { down_[keyCode] = false; downCount_--; }
        released_[keyCode] = true;
    }
    return consumed_[keyCode];
}

void System::endFrame() {
    std::memset(pressed_, 0, sizeof(pressed_)); std::memset(released_, 0, sizeof(released_));
    gCount_ = gRead_ = 0;
    int w = 0;
    for (int i = 0; i < nTouch_; i++) {
        Touch t = touch_[i];
        if (t.phase == (int)TouchPhase::Ended || t.phase == (int)TouchPhase::Cancelled) continue;       // finished last frame: drop
        t.dx = t.dy = 0;
        if (t.phase == (int)TouchPhase::Began || t.phase == (int)TouchPhase::Moved) t.phase = (int)TouchPhase::Stationary;
        touch_[w++] = t;
    }
    // Touches that ended since the previous tick were visible to scripts during this tick; they are dropped here.
    nTouch_ = w;
}

void System::reset() {
    std::memset(down_, 0, sizeof(down_)); std::memset(pressed_, 0, sizeof(pressed_)); std::memset(released_, 0, sizeof(released_));
    downCount_ = 0; lastKey_ = -1; meta_ = 0;
    nTouch_ = 0; pinching_ = false; gCount_ = gRead_ = 0; lastTapMs_ = -1e9; lastTapCount_ = 0;
}

int System::keyCodeFromName(const char* name) {
    if (!name || !*name) return -1;
    char n[24]; size_t L = std::strlen(name); if (L >= sizeof(n)) return -1;
    for (size_t i = 0; i <= L; i++) n[i] = (char)std::tolower((unsigned char)name[i]);
    if (L == 1) {
        if (n[0] >= 'a' && n[0] <= 'z') return 29 + (n[0] - 'a');       // KEYCODE_A..Z
        if (n[0] >= '0' && n[0] <= '9') return 7 + (n[0] - '0');        // KEYCODE_0..9
    }
    if (n[0] == 'f' && L >= 2 && L <= 3) { int v = std::atoi(n + 1); if (v >= 1 && v <= 12) return 131 + (v - 1); }   // KEYCODE_F1..F12
    struct E { const char* n; int c; };
    static const E T[] = {
        {"back",4},{"enter",66},{"return",66},{"space",62},{"escape",111},{"esc",111},{"tab",61},{"delete",67},{"backspace",67},
        {"up",19},{"down",20},{"left",21},{"right",22},{"center",23},{"volumeup",24},{"volumedown",25},{"menu",82},
        {"shift",59},{"alt",57},{"ctrl",113},{"control",113},
        {"buttona",96},{"buttonb",97},{"buttonx",99},{"buttony",100},{"buttonl1",102},{"buttonr1",103},{"start",108},{"select",109}
    };
    for (const E& e : T) if (!std::strcmp(n, e.n)) return e.c;
    return -1;
}

} // namespace AlphaInput
