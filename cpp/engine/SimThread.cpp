// engine/SimThread.cpp - see SimThread.h
#include "engine/SimThread.h"
#include "engine/SimLock.h"
#include "foundation/Profiler.h"
#include <android/log.h>
#include <pthread.h>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)

namespace SimThread {
namespace {

using Clock = std::chrono::steady_clock;

struct QueuedJob { Job fn; std::shared_ptr<std::atomic<bool>> done; };

std::thread                 gThread;
std::thread::id             gThreadId;
std::mutex                  gMutex;           // guards gJobs, gTick and the flags below
std::condition_variable     gWake;
std::deque<QueuedJob>       gJobs;
std::function<void(float)>  gTick;
bool                        gRunning   = false;
bool                        gTicking   = false;
bool                        gResetTime = true;
bool                        gFrameDone = false;   // set by notifyFrame(): the GL thread has just finished (swapped) a frame

void threadMain() {
    pthread_setname_np(pthread_self(), "AlphaSim");
    LOGI("simulation thread started (VM + engine logic run here; the GL thread only renders)");
    const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / kSimHz));
    Clock::time_point last = Clock::now();

    std::unique_lock<std::mutex> lk(gMutex);
    while (gRunning) {
        // 1. jobs (run unlocked: they take SimLock themselves around the shared-state parts)
        while (!gJobs.empty() && gRunning) {
            QueuedJob j = std::move(gJobs.front());
            gJobs.pop_front();
            lk.unlock();
            if (j.fn) j.fn();
            j.done->store(true, std::memory_order_release);
            lk.lock();
            gResetTime = true;      // a long job (compile) must not turn into one giant dt
        }
        if (!gRunning) break;

        // 2. one simulation step
        if (gTicking && gTick) {
            if (gResetTime) { last = Clock::now(); gResetTime = false; }
            const Clock::time_point now = Clock::now();
            float dt = std::chrono::duration<float>(now - last).count();
            last = now;
            if (dt > 0.05f) dt = 0.05f;
            if (dt < 1e-4f) dt = 1e-4f;
            std::function<void(float)> tick = gTick;
            lk.unlock();
            {
                const uint64_t waitFrom = Prof::nowNs();
                SimLock::Guard guard;
                Prof::addCpuNs(Prof::CpuLockSim, Prof::nowNs() - waitFrom);   // how long this tick waited for a running draw
                tick(dt);
            }
            lk.lock();
            // Frame-locked pacing: the next step starts when the GL thread reports the frame it was drawing is out (right after the swap),
            // so the camera / input state is stepped ONCE per displayed frame, whatever the display's refresh rate is. A free-running 60 Hz timer
            // beat against the vsync (frames that showed a step twice or none: visible judder). `period * 2` is only the fallback for when no
            // frames arrive (paused, surface lost): the game then keeps ticking at half rate instead of stalling.
            gFrameDone = false;                                        // a frame that ended while this step ran is covered by this step
            const Clock::time_point fallback = Clock::now() + period * 2;
            gWake.wait_until(lk, fallback, [] { return !gRunning || !gJobs.empty() || gFrameDone; });
        } else {
            gWake.wait(lk, [] { return !gRunning || !gJobs.empty() || (gTicking && gTick); });
        }
    }
    LOGI("simulation thread exited");
}

} // namespace

void start() {
    std::lock_guard<std::mutex> g(gMutex);
    if (gRunning) return;
    gRunning = true;
    gThread = std::thread(threadMain);
    gThreadId = gThread.get_id();
}

void notifyFrame() {
    {
        std::lock_guard<std::mutex> g(gMutex);
        gFrameDone = true;
    }
    gWake.notify_one();
}

void stop() {
    {
        std::lock_guard<std::mutex> g(gMutex);
        if (!gRunning) return;
        gRunning = false;
        gTicking = false;
        gJobs.clear();
    }
    gWake.notify_all();
    if (gThread.joinable()) gThread.join();
}

std::shared_ptr<std::atomic<bool>> post(Job job) {
    auto done = std::make_shared<std::atomic<bool>>(false);
    {
        std::lock_guard<std::mutex> g(gMutex);
        if (!gRunning) { done->store(true); return done; }          // no thread to run it (shut down): nothing to wait for
        gJobs.push_back({std::move(job), done});
    }
    gWake.notify_all();
    return done;
}

void runAndWait(Job job) {
    auto done = post(std::move(job));
    while (!done->load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

void setTick(std::function<void(float)> tick) {
    std::lock_guard<std::mutex> g(gMutex);
    gTick = std::move(tick);
}

void enableTicking(bool on) {
    { std::lock_guard<std::mutex> g(gMutex); gTicking = on; gResetTime = true; }
    gWake.notify_all();
}

void resetClock() {
    std::lock_guard<std::mutex> g(gMutex);
    gResetTime = true;
}


} // namespace SimThread
