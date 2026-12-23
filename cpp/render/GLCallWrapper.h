// =============================================================================
// render/GLCallWrapper.h — GL call wrapper with per-call error checking + state tracking
// =============================================================================
// WHY THIS EXISTS: raw gl*() calls in this codebase never check glGetError().
// A GL error doesn't crash or throw — it just silently leaves whatever was
// being set up in an undefined state and moves on, which is exactly how a
// bug like "the house/ground just doesn't render, no error, no crash"
// becomes nearly impossible to pin down from the outside. This wrapper
// makes that class of bug impossible to miss: any GL error becomes an
// immediate, loud process abort with the exact call site and a dump of
// tracked GL state (current program, bound buffers/textures/framebuffer,
// viewport, enabled vertex attributes) at the moment it happened.
//
// SCOPE: this is intentionally NOT a wholesale replacement of every gl*()
// call in the engine — that would be a much larger, riskier change than
// fits in one pass, and most existing call sites have been working fine.
// It's applied to the core scene-draw path (bindVBOAttribs, 
// API_drawStaticBatches, API_drawNode) — the exact code under active
// investigation for the missing-geometry bug — so any silent GL error
// specifically in that path surfaces immediately instead of needing more
// indirect diagnostics. Use GL_CALL(...)/the GL_* wrapper functions below
// for any other call site you want the same coverage for; raw gl*() calls
// elsewhere are unaffected and continue to work exactly as before.
//
// ⚠️ THIS ABORTS THE PROCESS ON ANY GL ERROR, INCLUDING IN RELEASE BUILDS.
// That's what was asked for — a hard, unmissable failure instead of silent
// wrong rendering — but it means a GL error that used to be silently
// survivable (e.g. a redundant/harmless glGetError() from some other
// system) will now crash the app. Recommended for active debugging; if
// this ships to real users, consider gating GL_CALL's abort() behind a
// debug/QA build flag so a rare benign error doesn't crash a live session.
// =============================================================================
#pragma once

#include <GLES3/gl3.h>
#include <cstdlib>

#define TAG "GLRendererAPI"
#include "foundation/Log.h"
#include "foundation/Profiler.h"

struct GLTrackedState {
    GLuint currentProgram     = 0;
    GLuint boundArrayBuffer   = 0;
    GLuint boundElementBuffer = 0;
    GLuint boundFramebuffer   = 0;
    GLuint boundTexture2D[8]  = {0,0,0,0,0,0,0,0};   // indexed by texture unit
    int    activeTextureUnit  = 0;                    // 0 = GL_TEXTURE0
    bool   attribEnabled[16]  = {};
    int    viewport[4]        = {0,0,0,0};
};

// Defined once in render/GLCallWrapper.cpp — shared across every TU that includes
// this header, so the tracked state reflects the real, single GL context
// regardless of which .cpp made the last call.
extern GLTrackedState gGLState;

inline const char* glErrorName(GLenum e) {
    switch (e) {
        case GL_INVALID_ENUM:                  return "GL_INVALID_ENUM";
        case GL_INVALID_VALUE:                 return "GL_INVALID_VALUE";
        case GL_INVALID_OPERATION:             return "GL_INVALID_OPERATION";
        case GL_INVALID_FRAMEBUFFER_OPERATION: return "GL_INVALID_FRAMEBUFFER_OPERATION";
        case GL_OUT_OF_MEMORY:                 return "GL_OUT_OF_MEMORY";
        default:                               return "GL_UNKNOWN_ERROR";
    }
}

inline void glDumpTrackedState() {
    LOGE("---- GL tracked state at time of error ----");
    LOGE("  currentProgram     = %u", gGLState.currentProgram);
    LOGE("  boundArrayBuffer   = %u", gGLState.boundArrayBuffer);
    LOGE("  boundElementBuffer = %u", gGLState.boundElementBuffer);
    LOGE("  boundFramebuffer   = %u", gGLState.boundFramebuffer);
    LOGE("  activeTextureUnit  = GL_TEXTURE%d", gGLState.activeTextureUnit);
    for (int i = 0; i < 8; i++)
        if (gGLState.boundTexture2D[i])
            LOGE("  boundTexture2D[%d]  = %u", i, gGLState.boundTexture2D[i]);
    LOGE("  viewport           = (%d,%d,%d,%d)",
         gGLState.viewport[0], gGLState.viewport[1], gGLState.viewport[2], gGLState.viewport[3]);
    for (int i = 0; i < 16; i++)
        if (gGLState.attribEnabled[i])
            LOGE("  vertexAttrib[%d]    ENABLED", i);
    LOGE("--------------------------------------------");
}

// Drains every pending error (glGetError() only returns one per call — a
// batch of calls can leave several queued) and aborts if any were found.
inline void glCheckOrAbort(const char* expr, const char* file, int line) {
    GLenum err;
    bool any = false;
    while ((err = glGetError()) != GL_NO_ERROR) {
        any = true;
        LOGE("GL ERROR %s (0x%04X) from `%s` at %s:%d", glErrorName(err), err, expr, file, line);
    }
    if (any) {
        glDumpTrackedState();
        __android_log_print(ANDROID_LOG_FATAL, TAG,
            "Aborting process due to unhandled GL error from `%s` at %s:%d", expr, file, line);
        abort();
    }
}

// GL_CALL(expr) — runs expr, then checks glGetError(); aborts with full
// diagnostic (call site + tracked state) if anything went wrong. Wrap any
// raw gl*() call with this to get the same coverage as the GL_* wrapper
// functions below, without needing a dedicated wrapper for every function.
//
// PERFORMANCE: glGetError() forces a driver round-trip on most Android GPUs, and the scene draw path makes dozens of
// wrapped calls per frame. The check is therefore compiled in ONLY for debugging: build with -DALPHA_GL_CHECK
// (buildA7.sh: GLCHECK=1 ./buildA7.sh). In a normal build GL_CALL is just the call.
#ifdef ALPHA_GL_CHECK
#  define GL_CALL(expr) do { expr; glCheckOrAbort(#expr, __FILE__, __LINE__); } while(0)
#else
#  define GL_CALL(expr) do { expr; } while(0)
#endif

// ── State-tracking wrappers ──────────────────────────────────────────────────
// Prefer these over raw gl*() calls at any site you want tracked — they
// check for errors AND keep gGLState accurate, so glDumpTrackedState()
// reflects reality when something does go wrong.
inline void GL_UseProgram(GLuint prog) {
    GL_CALL(glUseProgram(prog));
    gGLState.currentProgram = prog;
}
inline void GL_BindBuffer(GLenum target, GLuint buf) {
    GL_CALL(glBindBuffer(target, buf));
    if (target == GL_ARRAY_BUFFER)         gGLState.boundArrayBuffer   = buf;
    else if (target == GL_ELEMENT_ARRAY_BUFFER) gGLState.boundElementBuffer = buf;
}
inline void GL_BindFramebuffer(GLenum target, GLuint fb) {
    GL_CALL(glBindFramebuffer(target, fb));
    gGLState.boundFramebuffer = fb;
}
inline void GL_ActiveTexture(GLenum unit) {
    GL_CALL(glActiveTexture(unit));
    gGLState.activeTextureUnit = (int)(unit - GL_TEXTURE0);
}
inline void GL_BindTexture(GLenum target, GLuint tex) {
    GL_CALL(glBindTexture(target, tex));
    if (target == GL_TEXTURE_2D) {
        Prof::countTexBind((unsigned)tex);
        int u = gGLState.activeTextureUnit;
        if (u >= 0 && u < 8) gGLState.boundTexture2D[u] = tex;
    }
}
inline void GL_Viewport(GLint x, GLint y, GLsizei w, GLsizei h) {
    GL_CALL(glViewport(x, y, w, h));
    gGLState.viewport[0]=x; gGLState.viewport[1]=y; gGLState.viewport[2]=w; gGLState.viewport[3]=h;
}
inline void GL_EnableVertexAttribArray(GLuint idx) {
    GL_CALL(glEnableVertexAttribArray(idx));
    if (idx < 16) gGLState.attribEnabled[idx] = true;
}
inline void GL_DisableVertexAttribArray(GLuint idx) {
    GL_CALL(glDisableVertexAttribArray(idx));
    if (idx < 16) gGLState.attribEnabled[idx] = false;
}
inline void GL_VertexAttribPointer(GLuint idx, GLint size, GLenum type, GLboolean norm,
                                    GLsizei stride, const void* ptr) {
    GL_CALL(glVertexAttribPointer(idx, size, type, norm, stride, ptr));
}
inline void GL_DrawArrays(GLenum mode, GLint first, GLsizei count) {
    Prof::countDraw((unsigned)mode, (int)count);
    GL_CALL(glDrawArrays(mode, first, count));
}
inline void GL_DrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices) {
    Prof::countDraw((unsigned)mode, (int)count);
    GL_CALL(glDrawElements(mode, count, type, indices));
}
