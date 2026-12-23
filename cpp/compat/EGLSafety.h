// =============================================================================
// engine/compat/EGLSafety.h  —  EGL Context Validation & Fallback Layer
// =============================================================================
// Wraps all EGL operations defensively.  Never assumes a valid context exists.
// Fallback chain:
//   GLES3 + MSAA → GLES3 + no MSAA → GLES2 + no MSAA → failure dialog
//
// Usage:
//   EGLSafety::Config cfg;
//   cfg.preferGLES3 = true;
//   cfg.preferMSAA  = true;
//   EGLSafety::Result r = EGLSafety::createContext(display, cfg);
//   if (!r.ok) { /* fatal */ }
// =============================================================================

#pragma once

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <string>
#if __has_include(<GLES3/gl3.h>)
#include <GLES3/gl3.h>
#else
#include <GLES2/gl2.h>
#endif

namespace EGLSafety {

struct Config {
    bool preferGLES3  = true;
    bool preferMSAA   = false;
    int  msaaSamples  = 4;
    bool preferRGB888 = true;
    bool preferDepth24= true;
};

struct Result {
    bool          ok            = false;
    EGLContext    context       = EGL_NO_CONTEXT;
    EGLConfig     eglConfig     = nullptr;
    EGLSurface    surface       = EGL_NO_SURFACE;
    int           glesVersion   = 2;
    bool          msaaEnabled   = false;
    int           msaaSamples   = 0;
    int           depthBits     = 0;
    int           colorBits     = 0;
    std::string   failReason;
};

// Create a safe EGL context with the given preferences, falling back as needed.
// Caller provides an existing EGLDisplay (from eglGetDisplay).
// surface is the ANativeWindow surface.
Result createContext(EGLDisplay display, EGLNativeWindowType window,
                     const Config& cfg = Config{});

// Validate an existing context (call after resume / context restore)
bool validateContext(EGLDisplay display, EGLContext context);


// Check for EGL errors and log them
bool checkEGLError(const char* callSite);

// Flush EGL error queue
void flushEGLErrors();

} // namespace EGLSafety
