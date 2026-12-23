#pragma once
// =============================================================================
// engine/PostFX.h — screen-space post effects: BLOOM + vignette + chromatic aberration + film grain
//                   + sharpen. One offscreen scene pass, then a cheap composite to the screen.
//
// FRAME FLOW (app/AndroidEntry.cpp onRender):
//     PostFX::Begin(w, h)     // binds the offscreen scene target (no-op / returns false if disabled)
//     glClear ... TDWorld::render()
//     PostFX::End()           // bright-pass -> blur (quarter res, 2 iterations) -> composite to the screen
//     (UI is drawn afterwards, straight to the screen, so it is never bloomed)
//
// Anything that needs "the framebuffer the scene is being drawn into" (the shadow passes restore it when
// they finish) must bind PostFX::MainFB() instead of 0.
//
// SAFETY: if the FBO is incomplete or a shader fails to compile, PostFX disables itself, logs why, and the
// game renders exactly as before. Everything is GLES2-level (RGBA8 targets), so it works on any device.
// =============================================================================
#include <GLES2/gl2.h>

namespace PostFX {

struct Settings {
    bool  bloom          = false;   // all post effects are OFF by default: with none enabled the scene is drawn straight to the screen (no offscreen target, no full-screen passes)
    float bloomIntensity = 0.55f;   // how much glow is added
    float bloomThreshold = 0.62f;   // brightness (0..1) above which pixels start to glow
    float bloomSoftKnee  = 0.25f;   // width of the threshold ramp (soft edge, no hard cutoff)
    float bloomRadius    = 1.0f;    // blur spread multiplier
    float vignette       = 0.0f;   // 0 = off; darkens the screen corners
    float chromatic      = 0.0f; // 0 = off; colour fringing toward the edges (fraction of screen width)
    float grain          = 0.0f;  // 0 = off; film grain strength
    float sharpen        = 0.0f;   // 0 = off; unsharp mask on the final image
    float resolutionScale = 1.0f;  // 3D render resolution (0.5..1) as a fraction of the screen: <1 draws the scene smaller and upscales it; the UI stays full-res
};

Settings& Get();                   // live settings (change at runtime; Graphics.* in GScript does)
void SetBypass(bool on);           // Debug panel: skip the scene target + composite entirely (the frame is drawn straight to the screen)
bool Bypassed();
bool      Begin(int w, int h);     // true if the scene is now being drawn into the offscreen target
void      End();                   // runs the passes and presents to the default framebuffer
int       SceneW();                // size the 3D scene is drawn at (0 when PostFX is not active)
int       SceneH();
GLuint    MainFB();                // the FBO "restore the main target" must bind (0 when PostFX is not active)
void      OnContextLost();         // GL objects are gone (context recreated) — forget them
bool      Available();             // false once PostFX has disabled itself (FBO/shader failure)

} // namespace PostFX
