// =============================================================================
// engine/compat/RenderWatchdog.cpp  —  Frame Hang & GPU Timeout Detection
// =============================================================================

#include "RenderWatchdog.h"
#include <android/log.h>
#include <chrono>
#include <thread>
#include <mutex>
#include <atomic>
#include <string>
#include <condition_variable>

#define TAG  "RenderWatchdog"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGW(...) Log_write(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

namespace RenderWatchdog {

using Clock     = std::chrono::steady_clock;
using TimePoint = Clock::time_point;
using Ms        = std::chrono::milliseconds;

// ─────────────────────────────────────────────────────────────────────────────
// State
// ─────────────────────────────────────────────────────────────────────────────
static Config         s_cfg;
static std::thread    s_thread;
static std::mutex     s_mutex;
static std::condition_variable s_cv;

static std::atomic<bool>    s_running{false};
static std::atomic<bool>    s_inFrame{false};
static std::atomic<int64_t> s_frameBeginMs{0};
static std::atomic<int>     s_glErrorCount{0};
static std::atomic<bool>    s_hangDetected{false};
static std::string          s_hangReason;

static int64_t nowMs() {
    return std::chrono::duration_cast<Ms>(Clock::now().time_since_epoch()).count();
}

// ─────────────────────────────────────────────────────────────────────────────
// Watchdog thread
// ─────────────────────────────────────────────────────────────────────────────
static void watchdogThread() {
    LOGI("Watchdog thread started (hangThreshold=%dms, maxErrors=%d)",
         s_cfg.frameHangMs, s_cfg.maxGLErrors);

    while (s_running.load()) {
        // Poll every 500ms
        {
            std::unique_lock<std::mutex> lk(s_mutex);
            s_cv.wait_for(lk, Ms(500));
        }

        if (!s_running.load()) break;

        // Check frame hang
        if (s_inFrame.load()) {
            int64_t begin   = s_frameBeginMs.load();
            int64_t elapsed = nowMs() - begin;

            if (elapsed > s_cfg.frameHangMs) {
                std::string reason = "Frame stall detected: "
                                   + std::to_string(elapsed)
                                   + "ms without frameEnd() — GPU hang suspected";
                LOGE("WATCHDOG HANG: %s", reason.c_str());

                {
                    std::unique_lock<std::mutex> lk(s_mutex);
                    if (!s_hangDetected.load()) {
                        s_hangDetected.store(true);
                        s_hangReason = reason;
                    }
                }

                if (s_cfg.onHang) s_cfg.onHang(reason);

                // Reset inFrame so we don't fire repeatedly
                s_inFrame.store(false);
                s_frameBeginMs.store(0);
            }
        }

        // Check GL error spike
        int errors = s_glErrorCount.load();
        if (errors >= s_cfg.maxGLErrors) {
            std::string reason = "GL error spike: "
                               + std::to_string(errors)
                               + " consecutive errors — invalid GL state";
            LOGE("WATCHDOG ERRORS: %s", reason.c_str());

            {
                std::unique_lock<std::mutex> lk(s_mutex);
                if (!s_hangDetected.load()) {
                    s_hangDetected.store(true);
                    s_hangReason = reason;
                }
            }

            if (s_cfg.onHang) s_cfg.onHang(reason);
            s_glErrorCount.store(0);
        }
    }

    LOGI("Watchdog thread exited");
}

// ─────────────────────────────────────────────────────────────────────────────
// Public API
// ─────────────────────────────────────────────────────────────────────────────
void start(const Config& cfg) {
    if (s_running.load()) { LOGW("Already running"); return; }

    s_cfg          = cfg;
    s_running      = true;
    s_hangDetected = false;
    s_glErrorCount = 0;
    s_inFrame      = false;
    s_hangReason.clear();

    s_thread = std::thread(watchdogThread);
    LOGI("Started");
}

void stop() {
    if (!s_running.load()) return;
    s_running.store(false);
    s_cv.notify_all();
    if (s_thread.joinable()) s_thread.join();
    LOGI("Stopped");
}

void frameBegin() {
    s_inFrame.store(true);
    s_frameBeginMs.store(nowMs());
    // Reset per-frame error count
    s_glErrorCount.store(0);
}

void frameEnd() {
    s_inFrame.store(false);
    s_frameBeginMs.store(0);
}




} // namespace RenderWatchdog
