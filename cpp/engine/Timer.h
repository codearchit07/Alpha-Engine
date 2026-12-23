#pragma once
#include <functional>
#include <vector>
#include <string>
#include "../core/DirtyFlag.h"

// ── Timer ─────────────────────────────────────────────────────────────────────
// All timers pause/resume with Engine::onPause/onResume automatically.
// The TimerManager is updated by Engine::tick() — timers freeze when paused.
// ─────────────────────────────────────────────────────────────────────────────

struct TimerHandle { int id = -1; bool valid() const { return id >= 0; } };

struct TimerEntry {
    int                   id;
    float                 interval;
    float                 elapsed  = 0;
    int                   repeat   = 1;   // -1 = infinite
    int                   fired    = 0;
    bool                  active   = true;
    std::string           tag;
    std::function<void()> callback;
};

class TimerManager {
public:
    static TimerManager& get() { static TimerManager inst; return inst; }

    // Fire callback once after `delay` seconds
    TimerHandle once(float delay, std::function<void()> cb, const std::string& tag = "") {
        return add(delay, 1, std::move(cb), tag);
    }

    // Fire callback every `interval` seconds, `times` times (-1 = forever)
    TimerHandle repeat(float interval, int times, std::function<void()> cb,
                       const std::string& tag = "") {
        return add(interval, times, std::move(cb), tag);
    }

    // Infinite repeating timer
    TimerHandle loop(float interval, std::function<void()> cb,
                     const std::string& tag = "") {
        return add(interval, -1, std::move(cb), tag);
    }

    void cancel(TimerHandle h) {
        for(auto& t : timers) if(t.id == h.id) { t.active = false; break; }
    }

    void cancelAll(const std::string& tag) {
        for(auto& t : timers) if(t.tag == tag) t.active = false;
    }

    // Called by Engine::tick() — all timers frozen when Engine is paused
    void update(float dt) {
        for(auto& t : timers) {
            if(!t.active) continue;
            t.elapsed += dt;
            while(t.elapsed >= t.interval) {
                t.elapsed -= t.interval;
                if(t.callback) t.callback();
                t.fired++;
                if(t.repeat >= 0 && t.fired >= t.repeat) {
                    t.active = false;
                    break;
                }
                MARK_DIRTY;
            }
        }
        // Prune dead timers periodically
        if(!timers.empty() && timers.front().active == false) {
            timers.erase(
                std::remove_if(timers.begin(), timers.end(),
                               [](const TimerEntry& e){ return !e.active; }),
                timers.end());
        }
    }

    void pauseAll()  { paused = true;  }
    void resumeAll() { paused = false; }
    bool isPaused()  const { return paused; }

private:
    std::vector<TimerEntry> timers;
    int  nextId = 1;
    bool paused = false;

    TimerHandle add(float interval, int repeat,
                    std::function<void()> cb, const std::string& tag) {
        int id = nextId++;
        timers.push_back({ id, interval, 0, repeat, 0, true, tag, std::move(cb) });
        return { id };
    }
};

#define TIMERS TimerManager::get()
