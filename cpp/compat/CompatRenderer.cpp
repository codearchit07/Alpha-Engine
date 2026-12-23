// =============================================================================
// engine/compat/CompatRenderer.cpp  —  Safe Renderer Bootstrap & Integration
// =============================================================================

#include "CompatRenderer.h"
#include "GPUCompat.h"
#include "EGLSafety.h"
#include "GLGuard.h"
#include "SafeShaderCache.h"
#include "RenderWatchdog.h"
#include <android/log.h>
#include <atomic>
#include <string>

#define TAG  "CompatRenderer"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGW(...) Log_write(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

namespace CompatRenderer {

// ─────────────────────────────────────────────────────────────────────────────
// Module state
// ─────────────────────────────────────────────────────────────────────────────
static bool                      s_booted        = false;
static GPUCompat::RendererTier   s_tier          = GPUCompat::RendererTier::TIER_FATAL;
static std::atomic<bool>         s_hangRecovery{false};
static JNIEnv*                   s_lastEnv       = nullptr;
static jobject                   s_lastActivity  = nullptr;
static std::string               s_cacheBasePath;

int  BootResult::maxAtlasSize()       const { return GPUCompat::getFeatures().maxAtlasSize;}
bool BootResult::safeMode()           const { return GPUCompat::getFeatures().safeMode;    }

// ─────────────────────────────────────────────────────────────────────────────
// Watchdog hang callback — renderer auto-reset
// ─────────────────────────────────────────────────────────────────────────────
static void onRenderHang(const std::string& reason) {
    LOGE("RENDER HANG DETECTED: %s", reason.c_str());
    s_hangRecovery.store(true);
    // The next frameBegin() will detect this and skip/reset
}

// ─────────────────────────────────────────────────────────────────────────────
// Boot
// ─────────────────────────────────────────────────────────────────────────────
BootResult boot(JNIEnv*        env,
                jobject        activity,
                AAssetManager* /*assetMgr*/,
                int            surfaceW,
                int            surfaceH,
                const char*    cacheBasePath) {
    BootResult result;
    LOGI("CompatRenderer::boot  surface=%dx%d", surfaceW, surfaceH);

    s_lastEnv      = env;
    s_lastActivity = activity;
    if (cacheBasePath) s_cacheBasePath = cacheBasePath;

    // ── Step 1: GPU Compatibility probe ──────────────────────────────────────
    // (EGL context must already be current — created by GLSurfaceView before
    // onSurfaceCreated fires.  We validate it here rather than recreate it,
    // since GLSurfaceView owns the EGL lifecycle on Android.)
    GPUCompat::Result cr = GPUCompat::init(env, activity, nullptr, surfaceW, surfaceH);
    if (!cr.ok) {
        result.ok         = false;
        result.tier       = GPUCompat::RendererTier::TIER_FATAL;
        result.failReason = cr.failReason;
        LOGE("GPUCompat::init failed: %s", result.failReason.c_str());
        return result;
    }
    s_tier = cr.tier;

    // ── Step 2: Safe shader cache ─────────────────────────────────────────────
    SafeShaderCache::init(s_cacheBasePath.c_str(), cr.caps.shaderBinary);

    // If shader compiler is detected broken after init, force safe-mode shaders
    if (SafeShaderCache::isCompilerBroken()) {
        LOGE("Shader compiler broken — all shaders will use fallback");
        // The engine should check SafeShaderCache::isCompilerBroken() and
        // use getFallbackVertSrc()/getFallbackFragSrc() for all materials.
    }

    // ── Step 3: Render watchdog ───────────────────────────────────────────────
    RenderWatchdog::Config wdCfg;
    wdCfg.frameHangMs = 5000;
    wdCfg.maxGLErrors = 15;
    wdCfg.onHang      = onRenderHang;
    RenderWatchdog::start(wdCfg);

    // ── Step 4: Log full diagnostic report ───────────────────────────────────
    GPUCompat::logDiagnosticReport();

    // ── Done ─────────────────────────────────────────────────────────────────
    s_booted          = true;
    s_hangRecovery    = false;
    result.ok         = true;
    result.tier       = s_tier;

    const char* tierNames[] = {"TIER_0 (Safe-Mode)", "TIER_1 (Reduced)", "TIER_2 (Full)"};
    int ti = (int)s_tier;
    LOGI("Boot complete: %s", (ti >= 0 && ti <= 2) ? tierNames[ti] : "FATAL");
    return result;
}

// ─────────────────────────────────────────────────────────────────────────────
// Reboot (after context loss)
// ─────────────────────────────────────────────────────────────────────────────
BootResult reboot(JNIEnv* env, jobject activity) {
    LOGI("CompatRenderer::reboot");
    s_booted = false;

    SafeShaderCache::onContextLost();
    RenderWatchdog::stop();
    s_hangRecovery.store(false);

    // Re-run capability probes on the new context
    GPUCompat::Result cr = GPUCompat::reinit(env, activity);
    BootResult result;

    if (!cr.ok) {
        result.ok         = false;
        result.tier       = GPUCompat::RendererTier::TIER_FATAL;
        result.failReason = cr.failReason;
        LOGE("GPUCompat::reinit failed: %s", result.failReason.c_str());
        return result;
    }

    s_tier = cr.tier;
    SafeShaderCache::init(s_cacheBasePath.c_str(), cr.caps.shaderBinary);

    RenderWatchdog::Config wdCfg;
    wdCfg.frameHangMs = 5000;
    wdCfg.maxGLErrors = 15;
    wdCfg.onHang      = onRenderHang;
    RenderWatchdog::start(wdCfg);

    s_booted       = true;
    result.ok      = true;
    result.tier    = s_tier;
    LOGI("Reboot complete");
    return result;
}

// ─────────────────────────────────────────────────────────────────────────────
// Shutdown
// ─────────────────────────────────────────────────────────────────────────────
void shutdown() {
    RenderWatchdog::stop();
    SafeShaderCache::destroy();
    s_booted = false;
    LOGI("Shutdown complete");
}

// ─────────────────────────────────────────────────────────────────────────────
// Per-frame hooks
// ─────────────────────────────────────────────────────────────────────────────
bool frameBegin() {
    if (!s_booted) return false;

    // If watchdog detected a hang, skip this frame and allow recovery
    if (s_hangRecovery.load()) {
        LOGW("frameBegin: skipping frame — hang recovery in progress");
        s_hangRecovery.store(false); // allow next frame to try
        return false;
    }

    RenderWatchdog::frameBegin();
    GPUCompat::watchdogFrameBegin();
    GLGuard::flushErrors();
    return true;
}

void frameEnd() {
    if (!s_booted) return;
    GPUCompat::watchdogFrameEnd();
    RenderWatchdog::frameEnd();
}

// ─────────────────────────────────────────────────────────────────────────────
// Feature queries
// ─────────────────────────────────────────────────────────────────────────────
bool isEnabled(const char* feature) { return GPUCompat::isFeatureEnabled(feature); }
int  getMaxAtlasSize()  { return GPUCompat::getFeatures().maxAtlasSize; }
int  getMaxTextureSize(){ return GLGuard::getMaxTextureSize(); }
GPUCompat::RendererTier getTier() { return s_tier; }


} // namespace CompatRenderer
