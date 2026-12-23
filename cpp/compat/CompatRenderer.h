// =============================================================================
// engine/compat/CompatRenderer.h  —  Safe Renderer Bootstrap & Integration
// =============================================================================
// Drop-in replacement for initRenderer() that wraps the full compatibility
// stack around the existing engine.
//
// Initialization order (crash-safe):
//   1. EGLSafety::createContext()        — validated EGL, GLES3→GLES2 fallback
//   2. GPUCompat::init()                 — driver probe + capability test + tier
//   3. SafeShaderCache::init()           — binary cache with source fallback
//   4. RenderWatchdog::start()           — frame-hang detection
//   5. CompatRenderer::applyTierConfig() — configure engine subsystems per tier
//
// All downstream rendering code queries isEnabled() / getMaxAtlasSize() etc.
// rather than calling GL directly with assumptions.
//
// Integration with existing engine:
//   Replace:  initRenderer();
//   With:     CompatRenderer::boot(env, activity, assetMgr, w, h, basePath);
//
//   Replace:  glGenTextures(1, &id);
//   With:     id = GL_GUARD_TEX("myTexture");
//
//   Replace:  ProgramCache_getProgram(vs, fs, name);
//   With:     SafeShaderCache::getProgram(vs, fs, name).prog;
// =============================================================================

#pragma once

#include "GPUCompat.h"
#include "EGLSafety.h"
#include "GLGuard.h"
#include "SafeShaderCache.h"
#include "RenderWatchdog.h"
#include <jni.h>
#include <android/asset_manager.h>
#include <string>

namespace CompatRenderer {

// ─────────────────────────────────────────────────────────────────────────────
// Boot result
// ─────────────────────────────────────────────────────────────────────────────
struct BootResult {
    bool             ok          = false;
    GPUCompat::RendererTier tier = GPUCompat::RendererTier::TIER_FATAL;
    std::string      failReason;

    int  maxAtlasSize()       const;
    bool safeMode()           const;
};

// Primary boot — call once from JNI init.
// On failure: shows native Android dialog, returns result.ok == false.
// Engine must NOT proceed with rendering if result.ok is false.
BootResult boot(JNIEnv*        env,
                jobject        activity,
                AAssetManager* assetMgr,
                int            surfaceW,
                int            surfaceH,
                const char*    cacheBasePath);

// Call from reinit() / GL context restore.
BootResult reboot(JNIEnv* env, jobject activity);

// Call from onDestroy().
void shutdown();

// ─────────────────────────────────────────────────────────────────────────────
// Per-frame hooks (call from render loop)
// ─────────────────────────────────────────────────────────────────────────────

// Call BEFORE any GL work each frame.
// Checks watchdog, resets if needed, returns false if frame should be skipped.
bool frameBegin();

// Call AFTER eglSwapBuffers each frame.
void frameEnd();

// ─────────────────────────────────────────────────────────────────────────────
// Feature queries (safe to call from any thread after boot)
// ─────────────────────────────────────────────────────────────────────────────
bool isEnabled(const char* feature);  // "shadows", "postprocess", "hdr", ...
int  getMaxAtlasSize();
int  getMaxTextureSize();
GPUCompat::RendererTier getTier();


} // namespace CompatRenderer
