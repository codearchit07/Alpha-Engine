#pragma once
#include <functional>
#include <vector>
#include <cmath>
#include <algorithm>
#include "DirtyFlag.h"

// ── Easing functions ──────────────────────────────────────────────────────────
namespace Ease {
    inline float linear  (float t){ return t; }
    inline float inQuad  (float t){ return t*t; }
    inline float outQuad (float t){ return 1-(1-t)*(1-t); }
    inline float inOutQuad(float t){ return t<.5f?2*t*t:1-2*(1-t)*(1-t); }
    inline float inCubic (float t){ return t*t*t; }
    inline float outCubic(float t){ float u=1-t; return 1-u*u*u; }
    inline float inOutCubic(float t){ return t<.5f?4*t*t*t:1-(-2*t+2)*(-2*t+2)*(-2*t+2)/2; }
    inline float bounce  (float t){
        if(t<.364f) return 7.5625f*t*t;
        if(t<.727f){ t-=.545f; return 7.5625f*t*t+.75f; }
        if(t<.909f){ t-=.818f; return 7.5625f*t*t+.9375f; }
        t-=.955f; return 7.5625f*t*t+.984375f;
    }
    inline float elastic (float t){
        if(t==0||t==1) return t;
        return -powf(2,10*t-10)*sinf((t*10-10.75f)*2.0944f);
    }
    inline float outElastic(float t){
        if(t==0||t==1) return t;
        return powf(2,-10*t)*sinf((t*10-.75f)*2.0944f)+1;
    }
    inline float spring  (float t){
        return 1.f-(cosf(t*3.14159f*4.f)*expf(-t*8.f));
    }
    inline float backOut (float t){
        const float c1=1.70158f, c3=c1+1;
        return 1+c3*(t-1)*(t-1)*(t-1)+c1*(t-1)*(t-1);
    }
    inline float inBack  (float t){
        const float c1=1.70158f, c3=c1+1;
        return c3*t*t*t - c1*t*t;
    }
    // Alias so both names work
    inline float outBack (float t){ return backOut(t); }
}

using EaseFn = std::function<float(float)>;

// ── Single tween ──────────────────────────────────────────────────────────────
struct Tween {
    float*  target   = nullptr;
    float   from     = 0;
    float   to       = 0;
    float   duration = 0;
    float   elapsed  = 0;
    float   delay    = 0;
    bool    active   = false;
    bool    pingpong = false;
    int     repeat   = 0;     // -1 = infinite
    int     repeatsDone = 0;
    EaseFn  easing   = Ease::outQuad;
    std::function<void()> onComplete;
    std::function<void(float)> onUpdate;

    void update(float dt) {
        if(!active || !target) return;
        if(delay > 0){ delay -= dt; return; }

        elapsed += dt;
        float t = (duration > 0) ? elapsed/duration : 1.0f;

        if(t >= 1.0f) {
            t = 1.0f;
            *target = from + (to - from) * easing(t);
            if(onUpdate) onUpdate(*target);

            bool shouldRepeat = (repeat < 0) || (repeatsDone < repeat);
            if(shouldRepeat) {
                repeatsDone++;
                elapsed = 0;
                if(pingpong) std::swap(from, to);
            } else {
                active = false;
                if(onComplete) onComplete();
            }
            return;
        }
        *target = from + (to - from) * easing(t);
        if(onUpdate) onUpdate(*target);
    }

    Tween& then(std::function<void()> cb){ onComplete = cb; return *this; }
    Tween& loop(bool pp=false){ repeat=-1; pingpong=pp; return *this; }
    Tween& after(float d){ delay=d; return *this; }
};

// ── Global animation manager ──────────────────────────────────────────────────
class AnimManager {
public:
    static AnimManager& get() { static AnimManager inst; return inst; }

    // Animate a float from→to. Cancels any existing tween on the same target.
    Tween& to(float* target, float from, float toVal, float dur,
               EaseFn ease = Ease::outQuad) {
        // Cancel any existing tween on the same variable (prevents fighting tweens)
        for(auto& t : tweens)
            if(t.target == target && t.active) t.active = false;

        tweens.push_back({target, from, toVal, dur, 0, 0, true, false, 0, 0, ease});
        DirtyFlag::mark();
        return tweens.back();
    }

    Tween& toFrom(float* target, float toVal, float dur,
                   EaseFn ease = Ease::outQuad) {
        return to(target, *target, toVal, dur, ease);
    }

    // Update all tweens. Marks dirty for next frame if any tween is still active.
    // Returns true if any tweens ran this frame (caller can use for its own logic).
    bool update(float dt) {
        if(tweens.empty()) return false;
        for(auto& t : tweens) t.update(dt);
        tweens.erase(std::remove_if(tweens.begin(), tweens.end(),
            [](const Tween& t){ return !t.active; }), tweens.end());
        if(!tweens.empty()) DirtyFlag::mark(); // still animating — need next frame
        return true;
    }

    void cancel(float* target) {
        for(auto& t : tweens)
            if(t.target == target) t.active = false;
    }

    void clear()  { tweens.clear(); }
    int  count()  { return (int)tweens.size(); }

private:
    std::vector<Tween> tweens;
};

#define ANIM AnimManager::get()
