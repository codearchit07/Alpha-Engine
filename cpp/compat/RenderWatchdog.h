// =============================================================================
// engine/compat/RenderWatchdog.h  —  Frame Hang & GPU Timeout Detection
// =============================================================================
// Runs as a background monitor thread.
// Detects:
//   - GL frame hangs (render loop stalls > threshold)
//   - Broken swapchain (eglSwapBuffers never returns)
//   - Invalid GL state (error rate spike)
//   - GPU timeout (frame delta explodes)
//
// On detection: fires a callback so the engine can safely reset the renderer
// without crashing.
//
// Usage:
//   RenderWatchdog::Config cfg;
//   cfg.frameHangMs   = 5000;
//   cfg.onHang        = []{ /* reset renderer */ };
//   RenderWatchdog::start(cfg);
//
//   // Each frame:
//   RenderWatchdog::frameBegin();
//   /* ... render ... */
//   RenderWatchdog::frameEnd();
//
//   RenderWatchdog::stop(); // on destroy
// =============================================================================

#pragma once

#include <functional>
#include <atomic>
#include <thread>
#include <mutex>
#include <chrono>
#include <string>

namespace RenderWatchdog {

struct Config {
    int  frameHangMs   = 5000;  // ms with no frameEnd() before hang declared
    int  maxGLErrors   = 10;    // consecutive GL errors before state declared broken
    bool autoReset     = true;  // if true, fires onHang and resets internally
    std::function<void(const std::string& reason)> onHang;  // called on hang detection
};

// Start the watchdog background thread.
void start(const Config& cfg);

// Stop and join the background thread (call on destroy).
void stop();

// Call at the very start of each render frame (before any GL calls).
void frameBegin();

// Call at the very end of each render frame (after eglSwapBuffers).
void frameEnd();




} // namespace RenderWatchdog
