// =============================================================================
// engine/compat/EGLSafety.cpp  —  EGL Context Validation & Fallback Layer
// =============================================================================

#include "EGLSafety.h"
#include <android/log.h>
#include <cstring>

#define TAG  "EGLSafety"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGW(...) Log_write(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

namespace EGLSafety {

// ─────────────────────────────────────────────────────────────────────────────
// EGL error utilities
// ─────────────────────────────────────────────────────────────────────────────
static const char* eglErrorString(EGLint err) {
    switch (err) {
        case EGL_SUCCESS:             return "EGL_SUCCESS";
        case EGL_NOT_INITIALIZED:     return "EGL_NOT_INITIALIZED";
        case EGL_BAD_ACCESS:          return "EGL_BAD_ACCESS";
        case EGL_BAD_ALLOC:           return "EGL_BAD_ALLOC";
        case EGL_BAD_ATTRIBUTE:       return "EGL_BAD_ATTRIBUTE";
        case EGL_BAD_CONFIG:          return "EGL_BAD_CONFIG";
        case EGL_BAD_CONTEXT:         return "EGL_BAD_CONTEXT";
        case EGL_BAD_CURRENT_SURFACE: return "EGL_BAD_CURRENT_SURFACE";
        case EGL_BAD_DISPLAY:         return "EGL_BAD_DISPLAY";
        case EGL_BAD_MATCH:           return "EGL_BAD_MATCH";
        case EGL_BAD_NATIVE_PIXMAP:   return "EGL_BAD_NATIVE_PIXMAP";
        case EGL_BAD_NATIVE_WINDOW:   return "EGL_BAD_NATIVE_WINDOW";
        case EGL_BAD_PARAMETER:       return "EGL_BAD_PARAMETER";
        case EGL_BAD_SURFACE:         return "EGL_BAD_SURFACE";
        case EGL_CONTEXT_LOST:        return "EGL_CONTEXT_LOST";
        default:                      return "UNKNOWN_EGL_ERROR";
    }
}

void flushEGLErrors() {
    for (int i = 0; i < 16; i++) if (eglGetError() == EGL_SUCCESS) break;
}

bool checkEGLError(const char* callSite) {
    EGLint e = eglGetError();
    if (e == EGL_SUCCESS) return true;
    LOGE("EGL error %s (0x%x) at [%s]", eglErrorString(e), e,
         callSite ? callSite : "?");
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// Config chooser  (tries preferred → relaxed → minimal)
// ─────────────────────────────────────────────────────────────────────────────
struct AttribList {
    EGLint attrs[64];
    int    count = 0;
    void add(EGLint k, EGLint v) { attrs[count++] = k; attrs[count++] = v; }
    void end()                   { attrs[count++] = EGL_NONE; }
};

static EGLConfig chooseConfig(EGLDisplay display, int glesVersion,
                               bool msaa, int msaaSamples,
                               bool depth24, bool rgb888) {
    AttribList a;
    a.add(EGL_RENDERABLE_TYPE, glesVersion >= 3 ? EGL_OPENGL_ES3_BIT : EGL_OPENGL_ES2_BIT);
    a.add(EGL_SURFACE_TYPE,    EGL_WINDOW_BIT);
    a.add(EGL_RED_SIZE,        rgb888 ? 8 : 5);
    a.add(EGL_GREEN_SIZE,      rgb888 ? 8 : 6);
    a.add(EGL_BLUE_SIZE,       rgb888 ? 8 : 5);
    a.add(EGL_ALPHA_SIZE,      0);
    a.add(EGL_DEPTH_SIZE,      depth24 ? 24 : 16);
    if (msaa && msaaSamples > 1) {
        a.add(EGL_SAMPLE_BUFFERS, 1);
        a.add(EGL_SAMPLES,        msaaSamples);
    }
    a.end();

    EGLConfig cfg = nullptr;
    EGLint    num = 0;
    flushEGLErrors();
    if (eglChooseConfig(display, a.attrs, &cfg, 1, &num) == EGL_TRUE && num > 0)
        return cfg;
    return nullptr;
}

// ─────────────────────────────────────────────────────────────────────────────
// createContext  — full fallback chain
// ─────────────────────────────────────────────────────────────────────────────
Result createContext(EGLDisplay display, EGLNativeWindowType window,
                     const Config& cfg) {
    Result r;

    if (display == EGL_NO_DISPLAY) {
        r.failReason = "EGLDisplay is EGL_NO_DISPLAY";
        LOGE("%s", r.failReason.c_str());
        return r;
    }

    // ── Define fallback attempts ─────────────────────────────────────────────
    struct Attempt {
        int  glesVersion;
        bool msaa;
        int  msaaSamples;
        bool depth24;
        bool rgb888;
        const char* desc;
    };

    Attempt attempts[] = {
        // Preferred
        { cfg.preferGLES3 ? 3 : 2, cfg.preferMSAA, cfg.msaaSamples,
          cfg.preferDepth24, cfg.preferRGB888,
          "GLES3 + MSAA4 + D24 + RGB888" },
        // No MSAA
        { cfg.preferGLES3 ? 3 : 2, false, 0,
          cfg.preferDepth24, cfg.preferRGB888,
          "GLES3 + D24 + RGB888" },
        // GLES3 + depth16
        { 3, false, 0, false, true,
          "GLES3 + D16 + RGB888" },
        // GLES3 + RGB565
        { 3, false, 0, false, false,
          "GLES3 + D16 + RGB565" },
        // GLES2 fallback
        { 2, false, 0, false, true,
          "GLES2 + D16 + RGB888" },
        // GLES2 minimal
        { 2, false, 0, false, false,
          "GLES2 + D16 + RGB565" },
    };
    constexpr int kNumAttempts = (int)(sizeof(attempts) / sizeof(attempts[0]));

    for (int i = 0; i < kNumAttempts; i++) {
        const Attempt& a = attempts[i];
        LOGI("EGL attempt [%d/%d]: %s", i+1, kNumAttempts, a.desc);
        flushEGLErrors();

        EGLConfig eglCfg = chooseConfig(display, a.glesVersion,
                                        a.msaa, a.msaaSamples,
                                        a.depth24, a.rgb888);
        if (!eglCfg) {
            LOGW("  eglChooseConfig failed — skipping");
            continue;
        }

        // Create window surface
        EGLSurface surf = eglCreateWindowSurface(display, eglCfg, window, nullptr);
        if (surf == EGL_NO_SURFACE) {
            checkEGLError("eglCreateWindowSurface");
            continue;
        }

        // Create context
        EGLint ctxAttribs[] = {
            EGL_CONTEXT_CLIENT_VERSION, a.glesVersion,
            EGL_NONE
        };
        EGLContext ctx = eglCreateContext(display, eglCfg, EGL_NO_CONTEXT, ctxAttribs);
        if (ctx == EGL_NO_CONTEXT) {
            checkEGLError("eglCreateContext");
            eglDestroySurface(display, surf);
            continue;
        }

        // Make current
        if (eglMakeCurrent(display, surf, surf, ctx) == EGL_FALSE) {
            checkEGLError("eglMakeCurrent");
            eglDestroyContext(display, ctx);
            eglDestroySurface(display, surf);
            continue;
        }

        // Query actual values from the chosen config
        EGLint depthBits = 0, redBits = 0, greenBits = 0, blueBits = 0;
        eglGetConfigAttrib(display, eglCfg, EGL_DEPTH_SIZE,  &depthBits);
        eglGetConfigAttrib(display, eglCfg, EGL_RED_SIZE,    &redBits);
        eglGetConfigAttrib(display, eglCfg, EGL_GREEN_SIZE,  &greenBits);
        eglGetConfigAttrib(display, eglCfg, EGL_BLUE_SIZE,   &blueBits);

        r.ok          = true;
        r.context     = ctx;
        r.eglConfig   = eglCfg;
        r.surface     = surf;
        r.glesVersion = a.glesVersion;
        r.msaaEnabled = a.msaa;
        r.msaaSamples = a.msaa ? a.msaaSamples : 0;
        r.depthBits   = depthBits;
        r.colorBits   = redBits + greenBits + blueBits;

        LOGI("EGL OK: GLES%d depth=%d color=%d msaa=%d×%d",
             r.glesVersion, r.depthBits, r.colorBits,
             r.msaaEnabled, r.msaaSamples);
        return r;
    }

    r.failReason = "All EGL configuration attempts failed — no usable GL context.";
    LOGE("%s", r.failReason.c_str());
    return r;
}

// ─────────────────────────────────────────────────────────────────────────────
// Validate an existing context
// ─────────────────────────────────────────────────────────────────────────────
bool validateContext(EGLDisplay display, EGLContext context) {
    if (display == EGL_NO_DISPLAY || context == EGL_NO_CONTEXT) return false;
    flushEGLErrors();

    // eglGetCurrentContext must match
    EGLContext cur = eglGetCurrentContext();
    if (cur == EGL_NO_CONTEXT) {
        LOGW("validateContext: no current context");
        return false;
    }
    if (cur != context) {
        LOGW("validateContext: context mismatch");
        return false;
    }

    // Issue a trivial GL call — if driver is dead, this will error
    glGetError(); // flush
    GLint val = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &val);
    if (glGetError() != GL_NO_ERROR || val <= 0) {
        LOGE("validateContext: GL call failed — context is broken");
        return false;
    }

    return true;
}


} // namespace EGLSafety
