#pragma once
// =============================================================================
// engine/SimLock.h - the one lock between the SIMULATION thread and the GL (render) thread
// =============================================================================
// Two threads run the game:
//   * the simulation thread (engine/SimThread): the G# VM, scripts, physics, timers/tweens, UI state polling - everything
//     that decides what happens. The VM and the engine's world live on this one thread.
//   * the GL thread (GLSurfaceView): rendering only - draws the world and the UI, swaps buffers, owns every GL object.
//
// They share the world (node transforms, animators, camera) and the UI widget tree. A tick (simulation thread) and a draw
// (GL thread) never overlap: each holds SimLock for the duration of its pass. The GL thread also takes it for the short
// moments it mutates shared state from outside a draw (touch dispatch, resize, pause/resume). All the waiting - vsync and
// the swap - happens OUTSIDE the lock, which is exactly when the simulation runs.
//
// The lock is FAIR for two contenders (the classic gate + data pair): a thread that is waiting keeps the other from
// re-taking the lock first, so a GL thread that goes straight from one frame to the next cannot starve the simulation.
// It is NOT recursive: never take it while holding it.
// =============================================================================
#include <mutex>
#include <atomic>
#include <thread>
#include <functional>
#include <android/log.h>

class SimLock {
public:
    // Taking the lock while this thread already holds it used to deadlock silently (the GL thread froze: "RenderWatchdog: frame stall").
    // It is still a bug in the caller, but it is now REPORTED (logcat tag SimLock, first 16 times) and survived: the nested lock/unlock
    // pair is counted and does nothing, so the outer holder keeps the lock until its own unlock.
    static void lock() {
        const size_t me = self();
        if (owner().load(std::memory_order_relaxed) == me) { depth()++; reentered(); return; }
        gate().lock(); data().lock(); gate().unlock();
        owner().store(me, std::memory_order_relaxed);
    }
    static void unlock() {
        if (depth() > 0) { depth()--; return; }
        owner().store(0, std::memory_order_relaxed);
        data().unlock();
    }

    struct Guard {
        Guard()  { SimLock::lock(); }
        ~Guard() { SimLock::unlock(); }
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;
    };

    static int reentryCount() { return counter().load(); }      // for tests / diagnostics

private:
    static std::mutex& gate() { static std::mutex m; return m; }
    static std::mutex& data() { static std::mutex m; return m; }
    static std::atomic<size_t>& owner() { static std::atomic<size_t> o{0}; return o; }
    static int& depth() { static int d = 0; return d; }              // only touched by the thread that owns the lock
    static std::atomic<int>& counter() { static std::atomic<int> c{0}; return c; }
    static size_t self() { return std::hash<std::thread::id>{}(std::this_thread::get_id()) | 1u; }
    static void reentered() {
        const int n = ++counter();
        if (n <= 16) __android_log_print(ANDROID_LOG_ERROR, "SimLock", "SimLock taken while already held by this thread (#%d): a nested lock was ignored. Find the caller: a function that runs under the lock must not lock again.", n);
    }
};
