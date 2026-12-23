// =============================================================================
// engine/compat/GPUCompat.h  —  GPU Compatibility & Safety Framework
// =============================================================================
// Commercial-grade defensive rendering layer for hostile Android environments.
//
// Architecture (initialization order):
//   1. EGLSafety       — validate/create EGL context with fallbacks
//   2. DriverProfile   — detect GPU vendor, renderer, emulator
//   3. CapabilityProbe — runtime-test every GL feature (never trust glGetString)
//   4. RendererTier    — select safest rendering tier automatically
//   5. GLGuard         — wrap all GL calls with NULL-check + error tracking
//   6. RenderWatchdog  — frame-hang detection, auto-reset
//   7. FailureUI       — native Android dialog on unrecoverable failure
//
// Usage (from JNI init):
//   GPUCompat::Result r = GPUCompat::init(env, activity, assetMgr, w, h);
//   if (!r.ok) { /* engine already showed dialog, exit */ return; }
//   // r.tier tells you which RendererTier was selected
// =============================================================================

#pragma once

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <android/asset_manager.h>
#include <jni.h>
#include <string>
#include <vector>
#include <functional>
#include <atomic>
#include <mutex>

namespace GPUCompat {

// ─────────────────────────────────────────────────────────────────────────────
// Renderer Tiers
// ─────────────────────────────────────────────────────────────────────────────
enum class RendererTier : int {
    TIER_FATAL    = -1,  // Unrecoverable — show dialog and stop
    TIER_0        =  0,  // GLES2 safe-mode: no shadows, no postprocess, no HDR
    TIER_1        =  1,  // Reduced: smaller atlas, reduced render targets
    TIER_2        =  2,  // Full renderer
};

// ─────────────────────────────────────────────────────────────────────────────
// Failure Codes (shown in Android dialog)
// ─────────────────────────────────────────────────────────────────────────────
enum class FailCode : int {
    OK = 0,
    BROKEN_EGL_CONTEXT,
    GLES3_REQUIRED,
    INVALID_GPU_DRIVER,
    GPU_MEMORY_TOO_LOW,
    BROKEN_FRAMEBUFFER_DRIVER,
    SHADER_BINARY_PIPELINE_UNSUPPORTED,
    UNSUPPORTED_TEXTURE_FORMAT,
    EMULATOR_GPU_CRASH_RISK,
    DRIVER_RETURNED_INVALID_GL_OBJECT,
    SHADER_COMPILER_FAILED,
    UNSTABLE_EXTENSION_IMPLEMENTATION,
    BROKEN_VBO_DRIVER,
    BROKEN_SHADER_LINKER,
    NULL_GL_FUNCTIONS,
};

const char* failCodeString(FailCode c);

// ─────────────────────────────────────────────────────────────────────────────
// Capability Flags  (each is probed at runtime, not trusted from glGetString)
// ─────────────────────────────────────────────────────────────────────────────
struct Caps {
    // Core status
    bool gles3             = false;
    bool validDriver       = false;

    // Buffer objects
    bool vbo               = false;
    bool vao               = false;
    bool pbo               = false;

    // Framebuffer
    bool fbo               = false;
    bool fboDepthTexture   = false;
    bool fboMRT            = false;
    bool fboMSAA           = false;
    bool fboFloat          = false;

    // Textures
    bool textureNPOT       = false;
    bool textureFloat      = false;
    bool textureHalfFloat  = false;
    bool textureArrays     = false;
    bool textureDXT        = false;
    bool textureETC2       = false;
    bool textureASTC       = false;
    bool depthTexture      = false;

    // Shaders
    bool shaderBinary      = false;
    bool shaderBinaryOES   = false;
    bool instancedDraw     = false;

    // Memory
    int  estimatedVRAMMB   = 0;
    bool memoryLow         = false;

    // Shadow / postprocess  (derived from the above)
    bool canShadow         = false;
    bool canPostprocess    = false;
    bool canHDR            = false;
    bool canInstancing     = false;
    bool canMRT            = false;
};

// ─────────────────────────────────────────────────────────────────────────────
// Driver Profile
// ─────────────────────────────────────────────────────────────────────────────
enum class GPUVendor { UNKNOWN, QUALCOMM, ARM_MALI, IMAGINATION_POWERVR,
                       NVIDIA, SAMSUNG, VIVANTE, BROADCOM, APPLE, SWIFTSHADER,
                       MESA, ANGLE, VIRTUALBOX, EMULATOR_GENERIC };

struct DriverProfile {
    GPUVendor vendor          = GPUVendor::UNKNOWN;
    std::string vendorStr;
    std::string rendererStr;
    std::string versionStr;

    bool isEmulator           = false;
    bool isSoftwareRenderer   = false;
    bool isAngle              = false;
    bool isMesa               = false;
    bool isBlueStacks         = false;
    bool isLDPlayer           = false;
    bool isNox                = false;
    bool isMuMu               = false;
    bool isVMOS               = false;
    bool isVPhoneGaga         = false;
    bool isGenymotion         = false;
    bool isSwiftShader        = false;
    bool isVirtualBox         = false;
    bool isAASEmulator        = false;  // Android Studio Emulator
    bool validDriver = false;

    // Known broken behaviour flags set from driver blacklist
    bool brokenFBOAttach      = false;
    bool brokenShaderBinary   = false;
    bool brokenVAO            = false;
    bool brokenMRT            = false;
    bool brokenDepthTexture   = false;
    bool brokenInstancedDraw  = false;
    bool brokenFloatTex       = false;
    bool gpuCrashRisk         = false;

    int  glesMinorVersion     = 0;
    int  glesMajorVersion     = 2;
};

// ─────────────────────────────────────────────────────────────────────────────
// Initialization Result
// ─────────────────────────────────────────────────────────────────────────────
struct Result {
    bool         ok       = false;
    RendererTier tier     = RendererTier::TIER_FATAL;
    FailCode     failCode = FailCode::OK;
    std::string  failReason;  // human-readable detail for dialog
    Caps         caps;
    DriverProfile driver;
};

// ─────────────────────────────────────────────────────────────────────────────
// Feature Toggle — runtime enable/disable any rendering system
// ─────────────────────────────────────────────────────────────────────────────
struct FeatureFlags {
    bool shadows        = false;
    bool postprocess    = false;
    bool hdr            = false;
    bool shaderCache    = false;
    bool instancing     = false;
    bool mrt            = false;
    bool msaa           = false;
    bool floatTextures  = false;
    bool depthTextures  = false;
    bool textureArrays  = false;
    bool vao            = false;
    bool pbo            = false;
    int  maxAtlasSize   = 512;
    int  maxTexSize     = 512;
    bool reducedShaders = false;
    bool safeMode       = false;
};

// ─────────────────────────────────────────────────────────────────────────────
// Public API
// ─────────────────────────────────────────────────────────────────────────────

// Primary init — call ONCE after EGL context is ready.
// Runs full capability probing, driver identification, tier selection.
// On failure, shows native Android dialog and returns result.ok == false.
Result init(JNIEnv* env, jobject activity, AAssetManager* assetMgr,
            int surfaceW, int surfaceH);

// Call after GL context loss/restore — retests capabilities on new context.
Result reinit(JNIEnv* env, jobject activity);

const FeatureFlags& getFeatures();
RendererTier        getTier();
bool                isFeatureEnabled(const char* featureName);

// Show failure dialog from any thread (posts to UI thread via JNI)
void showFailureDialog(JNIEnv* env, jobject activity,
                       FailCode code, const std::string& detail = "");

// Diagnostics — writes full GPU/driver/feature report to logcat
void logDiagnosticReport();

// Watchdog — call at start and end of each render frame
void watchdogFrameBegin();
void watchdogFrameEnd();
bool watchdogTriggered();   // true if hang detected; caller should reset renderer



} // namespace GPUCompat
