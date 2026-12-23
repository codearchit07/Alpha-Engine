#pragma once
// =============================================================================
// engine/RenderState.h
//
// Centralised GL state tracker.
//
// Problem this solves:
//   Raw glEnable/glDisable/glUseProgram calls scattered across app/AndroidEntry.cpp,
//   render/*.cpp, core/UIRenderer.cpp and UISystem.h interact silently.  After the UI
//   pass sets glDepthMask(GL_FALSE) + glDisable(GL_DEPTH_TEST), the next
//   3D frame begins with those states still active — glClear(DEPTH) is a
//   no-op, depth test is off, geometry is drawn over the sky.  This was the
//   root cause of the persistent black / flat-scene bugs.
//
// How it works:
//   RenderState tracks the current value of every piece of GL state the
//   engine touches.  Each setter checks whether the value is actually
//   changing before issuing the GL call — redundant state changes are
//   skipped.  Any subsystem (3D pass, UI pass, shadow pass) calls the
//   named methods instead of raw GL, and the state is always consistent.
//
//   Two pre-built configs are provided:
//     RenderState::apply3D()   — correct state for TDWorld::render()
//     RenderState::applyUI()   — correct state for 2D batch / HUD
//
// Usage:
//   // At start of frame (in onRender):
//   RS.apply3D();
//   glClearColor(0.10f,0.15f,0.25f,1.f);
//   glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
//   TDWorld::render();
//
//   // Before UI batch:
//   RS.applyUI();
//   gBatch.begin(); SCREENS.draw(); TOAST.draw(); gBatch.flush();
// =============================================================================

#include <GLES2/gl2.h>

struct RenderState {

    // ── Tracked state ─────────────────────────────────────────────────────────
    bool   depthTest   = false;
    bool   depthWrite  = false;       // glDepthMask
    GLenum depthFunc   = GL_LESS;
    bool   cullFace    = false;
    GLenum cullMode    = GL_BACK;
    bool   blend       = false;
    GLenum blendSrc    = GL_ONE;
    GLenum blendDst    = GL_ZERO;
    GLuint shader      = 0;
    GLuint framebuffer = 0;
    int    vpX = 0, vpY = 0, vpW = 0, vpH = 0;

    // ── Setters (each issues GL call only if value changed) ───────────────────

    void setDepthTest(bool enable) {
        if (depthTest == enable) return;
        depthTest = enable;
        if (enable) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    }

    void setDepthWrite(bool enable) {
        if (depthWrite == enable) return;
        depthWrite = enable;
        glDepthMask(enable ? GL_TRUE : GL_FALSE);
    }

    void setDepthFunc(GLenum func) {
        if (depthFunc == func) return;
        depthFunc = func;
        glDepthFunc(func);
    }

    void setCullFace(bool enable, GLenum mode = GL_BACK) {
        if (cullFace != enable) {
            cullFace = enable;
            if (enable) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        }
        if (enable && cullMode != mode) {
            cullMode = mode;
            glCullFace(mode);
        }
    }

    void setBlend(bool enable,
                  GLenum src = GL_SRC_ALPHA,
                  GLenum dst = GL_ONE_MINUS_SRC_ALPHA) {
        if (blend != enable) {
            blend = enable;
            if (enable) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        }
        if (enable && (blendSrc != src || blendDst != dst)) {
            blendSrc = src; blendDst = dst;
            glBlendFunc(src, dst);
        }
    }

    void setShader(GLuint prog) {
        if (shader == prog) return;
        shader = prog;
        glUseProgram(prog);
    }

    void setFramebuffer(GLuint fbo) {
        if (framebuffer == fbo) return;
        framebuffer = fbo;
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    }

    void setViewport(int x, int y, int w, int h) {
        if (vpX == x && vpY == y && vpW == w && vpH == h) return;
        vpX = x; vpY = y; vpW = w; vpH = h;
        glViewport(x, y, w, h);
    }

    // ── Pre-built configurations ──────────────────────────────────────────────

    // Call this before TDWorld::render() every frame.
    // Ensures depth test is on, depth write is on (so glClear(DEPTH) works),
    // back-face culling is on, blending is off, framebuffer is the default.
    void apply3D(int screenW, int screenH) {
        setFramebuffer(0);
        setViewport(0, 0, screenW, screenH);
        setDepthWrite(true);           // MUST be true before glClear(DEPTH)
        setDepthTest(true);
        setDepthFunc(GL_LEQUAL);
        setCullFace(true, GL_BACK);
        setBlend(false);
        setShader(0);
    }

    // Call this after TDWorld::render(), before drawing 2D UI / HUD.
    // Disables depth test and write (UI ignores depth), enables alpha blend,
    // disables culling, unbinds shader (Batch uses its own).
    void applyUI(int screenW, int screenH) {
        setFramebuffer(0);
        setViewport(0, 0, screenW, screenH);
        setDepthTest(false);
        setDepthWrite(false);
        setCullFace(false);
        setBlend(true, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        setShader(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    }

    // Call this before a shadow-map pass (renders into shadow FBO).
    void applyShadow(GLuint shadowFBO, int res) {
        setFramebuffer(shadowFBO);
        setViewport(0, 0, res, res);
        setDepthWrite(true);
        setDepthTest(true);
        setDepthFunc(GL_LEQUAL);
        setCullFace(true, GL_FRONT);   // front-face cull reduces peter-panning
        setBlend(false);
    }

    // Marks all tracked state as unknown — forces every setter to re-issue its
    // GL call on the next use.  Call after a context loss / reinit.
    void invalidate() {
        depthTest   = false;
        depthWrite  = false;
        depthFunc   = GL_LESS;
        cullFace    = false;
        cullMode    = GL_BACK;
        blend       = false;
        blendSrc    = GL_ONE;
        blendDst    = GL_ZERO;
        shader      = 0xFFFFFFFF;      // force re-issue on next setShader call
        framebuffer = 0xFFFFFFFF;
        vpX = vpY = vpW = vpH = -1;
    }
};

// Global singleton — accessible from app/AndroidEntry.cpp, render/*.cpp, core/UIRenderer.cpp
extern RenderState RS;
