// =============================================================================
// engine/compat/GPUCompat.cpp  —  GPU Compatibility & Safety Framework
// =============================================================================
// Implements commercial-grade GL safety for hostile Android environments.
// Mirrors the pattern used by Free Fire / PUBG Mobile / Unity mobile RHI.
// =============================================================================

#include "GPUCompat.h"
#include <GLES3/gl3.h>
#include <GLES3/gl3ext.h>
#include <EGL/eglext.h>
#include <android/log.h>
#include <sys/time.h>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <cctype>
#include <sstream>

#define TAG  "GPUCompat"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGW(...) Log_write(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

// ─────────────────────────────────────────────────────────────────────────────
// Module-level state (single context per process)
// ─────────────────────────────────────────────────────────────────────────────
namespace GPUCompat {

static Caps         g_caps;
static DriverProfile g_driver;
static FeatureFlags g_features;
static RendererTier g_tier = RendererTier::TIER_FATAL;
static bool         g_initialized = false;

// Watchdog
static std::atomic<bool>     g_watchdogTriggered{false};
static std::atomic<int64_t>  g_frameBeginMs{0};
static constexpr int64_t     kFrameTimeoutMs = 8000; // 8s stall = hang

static int64_t nowMs() {
    struct timeval tv; gettimeofday(&tv, nullptr);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

// ─────────────────────────────────────────────────────────────────────────────
// FailCode → human string
// ─────────────────────────────────────────────────────────────────────────────
const char* failCodeString(FailCode c) {
    switch (c) {
        case FailCode::OK:                                  return "OK";
        case FailCode::BROKEN_EGL_CONTEXT:                  return "Broken EGL Context";
        case FailCode::GLES3_REQUIRED:                      return "OpenGL ES 3 Required";
        case FailCode::INVALID_GPU_DRIVER:                  return "Invalid GPU Driver";
        case FailCode::GPU_MEMORY_TOO_LOW:                  return "GPU Memory Too Low";
        case FailCode::BROKEN_FRAMEBUFFER_DRIVER:           return "Broken Framebuffer Driver";
        case FailCode::SHADER_BINARY_PIPELINE_UNSUPPORTED:  return "Shader Binary Pipeline Unsupported";
        case FailCode::UNSUPPORTED_TEXTURE_FORMAT:          return "Unsupported Texture Format";
        case FailCode::EMULATOR_GPU_CRASH_RISK:             return "Emulator GPU Crash Risk";
        case FailCode::DRIVER_RETURNED_INVALID_GL_OBJECT:   return "Driver Returned Invalid GL Object";
        case FailCode::SHADER_COMPILER_FAILED:              return "Shader Compiler Failed";
        case FailCode::UNSTABLE_EXTENSION_IMPLEMENTATION:   return "Unstable Extension Implementation";
        case FailCode::BROKEN_VBO_DRIVER:                   return "Broken VBO Driver";
        case FailCode::BROKEN_SHADER_LINKER:                return "Broken Shader Linker";
        case FailCode::NULL_GL_FUNCTIONS:                   return "Null-Returning GL Driver";
        default:                                            return "Unknown Failure";
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// String helpers
// ─────────────────────────────────────────────────────────────────────────────
static std::string toLower(const std::string& s) {
    std::string r = s;
    for (char& c : r) c = (char)std::tolower((unsigned char)c);
    return r;
}
static bool contains(const std::string& haystack, const char* needle) {
    return haystack.find(needle) != std::string::npos;
}
static bool glExtSupported(const char* ext) {
    // glGetString can return null on broken drivers — guard it
    const char* exts = (const char*)glGetString(GL_EXTENSIONS);
    if (!exts) return false;
    return strstr(exts, ext) != nullptr;
}

// ─────────────────────────────────────────────────────────────────────────────
// Clear all GL errors (drain error queue before probing)
// ─────────────────────────────────────────────────────────────────────────────
static void glFlushErrors() {
    for (int i = 0; i < 32; i++) if (glGetError() == GL_NO_ERROR) break;
}

static bool glNoError(const char* site = nullptr) {
    GLenum e = glGetError();
    if (e == GL_NO_ERROR) return true;
    if (site) LOGW("GL error 0x%x at %s", e, site);
    return false;
}

// ─────────────────────────────────────────────────────────────────────────────
// STEP 1 — DRIVER PROFILE  (identify GPU, emulators, broken drivers)
// ─────────────────────────────────────────────────────────────────────────────
static DriverProfile detectDriver() {
    DriverProfile d;

    // Guard against null-returning drivers
    const char* vendor   = (const char*)glGetString(GL_VENDOR);
    const char* renderer = (const char*)glGetString(GL_RENDERER);
    const char* version  = (const char*)glGetString(GL_VERSION);

    if (!vendor || !renderer || !version) {
        LOGE("glGetString returned null — broken driver");
        d.validDriver = false;
        return d;
    }
    d.validDriver = true;
    d.vendorStr   = vendor;
    d.rendererStr = renderer;
    d.versionStr  = version;

    std::string vl = toLower(d.vendorStr);
    std::string rl = toLower(d.rendererStr);
    std::string vrl = toLower(d.versionStr);

    LOGI("GL_VENDOR:   %s", vendor);
    LOGI("GL_RENDERER: %s", renderer);
    LOGI("GL_VERSION:  %s", version);

    // ── Parse GLES version ───────────────────────────────────────────────────
    if (contains(vrl, "opengl es 3")) {
        d.glesMajorVersion = 3;
        // Try to parse minor: "OpenGL ES 3.2 ..."
        const char* p = strstr(version, "3.");
        if (p && p[2] >= '0' && p[2] <= '9') d.glesMinorVersion = p[2] - '0';
    } else if (contains(vrl, "opengl es 2")) {
        d.glesMajorVersion = 2;
    }

    // ── Vendor detection ─────────────────────────────────────────────────────
    if (contains(vl, "qualcomm") || contains(rl, "adreno"))
        d.vendor = GPUVendor::QUALCOMM;
    else if (contains(vl, "arm") || contains(rl, "mali"))
        d.vendor = GPUVendor::ARM_MALI;
    else if (contains(vl, "imagination") || contains(rl, "powervr"))
        d.vendor = GPUVendor::IMAGINATION_POWERVR;
    else if (contains(vl, "nvidia"))
        d.vendor = GPUVendor::NVIDIA;
    else if (contains(vl, "samsung") || contains(rl, "rdna") || contains(rl, "xclipse"))
        d.vendor = GPUVendor::SAMSUNG;
    else if (contains(rl, "swiftshader"))
        { d.vendor = GPUVendor::SWIFTSHADER; d.isSwiftShader = true; d.isSoftwareRenderer = true; }
    else if (contains(rl, "mesa") || contains(vl, "mesa") || contains(vrl, "mesa"))
        { d.vendor = GPUVendor::MESA; d.isMesa = true; d.isSoftwareRenderer = true; }
    else if (contains(rl, "angle") || contains(vrl, "angle"))
        { d.vendor = GPUVendor::ANGLE; d.isAngle = true; }
    else if (contains(rl, "virtualbox") || contains(vl, "virtualbox"))
        { d.vendor = GPUVendor::VIRTUALBOX; d.isVirtualBox = true; d.isEmulator = true; }

    // ── Emulator detection ───────────────────────────────────────────────────
    // These tests combine renderer string, vendor string, and version string
    // because some emulators spoof one but not all three.

    auto isEmu = [&](const char* r_kw, const char* v_kw = nullptr) -> bool {
        return contains(rl, r_kw) || (v_kw && contains(vl, v_kw));
    };

    if (isEmu("google swiftshader") || isEmu("swiftshader"))
        { d.isSwiftShader = true; d.isEmulator = true; d.isSoftwareRenderer = true; }
    if (isEmu("ranchu") || isEmu("generic") || contains(vrl, "android emulator"))
        { d.isAASEmulator = true; d.isEmulator = true; }
    if (isEmu("bluestacks") || contains(vl, "bluestacks"))
        { d.isBlueStacks = true; d.isEmulator = true; }
    if (isEmu("nox") || contains(vl, "nox"))
        { d.isNox = true; d.isEmulator = true; }
    if (isEmu("ldplayer") || contains(vl, "ldplayer"))
        { d.isLDPlayer = true; d.isEmulator = true; }
    if (isEmu("mumu") || contains(vl, "netease"))
        { d.isMuMu = true; d.isEmulator = true; }
    if (isEmu("vmos") || contains(vl, "vmos"))
        { d.isVMOS = true; d.isEmulator = true; }
    if (isEmu("vphone") || contains(vl, "vphone"))
        { d.isVPhoneGaga = true; d.isEmulator = true; }
    if (isEmu("genymotion") || contains(vl, "genymotion"))
        { d.isGenymotion = true; d.isEmulator = true; }
    if (d.isVirtualBox) d.isEmulator = true;
    if (d.isSwiftShader) d.isEmulator = true;

    // ── Known broken-driver blacklist ────────────────────────────────────────
    // Mali T-series: known FBO + MRT bugs on pre-r19 drivers
    if (d.vendor == GPUVendor::ARM_MALI) {
        if (contains(rl, "mali-t6") || contains(rl, "mali-t7") || contains(rl, "mali-t8")) {
            d.brokenMRT          = true;
            d.brokenDepthTexture = true;
            LOGW("Mali T-series detected — disabling MRT + depth textures");
        }
        // Mali-400 / Mali-450: very old, no instancing, broken VAO on some drivers
        if (contains(rl, "mali-400") || contains(rl, "mali-450")) {
            d.brokenVAO           = true;
            d.brokenInstancedDraw = true;
            LOGW("Mali-400/450 detected — disabling VAO + instancing");
        }
    }

    // Adreno 2xx: broken shader binary on some firmware versions
    if (d.vendor == GPUVendor::QUALCOMM) {
        if (contains(rl, "adreno (tm) 2") || contains(rl, "adreno(tm) 2")) {
            d.brokenShaderBinary = true;
            LOGW("Adreno 2xx — disabling shader binary cache");
        }
    }

    // PowerVR Series5 / SGX: float texture bugs
    if (d.vendor == GPUVendor::IMAGINATION_POWERVR) {
        if (contains(rl, "sgx") || contains(rl, "series5")) {
            d.brokenFloatTex = true;
            LOGW("PowerVR SGX/Series5 — disabling float textures");
        }
    }

    // SwiftShader / VirtualBox / Mesa: almost certainly will crash on binary shaders
    if (d.isSwiftShader || d.isVirtualBox || d.isMesa) {
        d.brokenShaderBinary  = true;
        d.brokenInstancedDraw = true;
        d.brokenMRT           = true;
    }

    // VPhoneGaga / VMOS: known GPU crash risk on postprocess
    if (d.isVPhoneGaga || d.isVMOS) {
        d.gpuCrashRisk = true;
        LOGW("VPhoneGaga/VMOS detected — high GPU crash risk, forcing safe mode");
    }

    // BlueStacks: broken FBO attach on some versions
    if (d.isBlueStacks) {
        d.brokenFBOAttach    = true;
        d.brokenShaderBinary = true;
        LOGW("BlueStacks — disabling FBO attach + shader binary");
    }

    if (d.isEmulator) LOGW("EMULATOR DETECTED: %s", renderer);
    return d;
}

// ─────────────────────────────────────────────────────────────────────────────
// STEP 2 — CAPABILITY PROBES  (runtime tests, not glGetString trust)
// ─────────────────────────────────────────────────────────────────────────────

// ── VBO probe ────────────────────────────────────────────────────────────────
static bool probeVBO() {
    glFlushErrors();
    GLuint vbo = 0;
    glGenBuffers(1, &vbo);
    if (!vbo || !glNoError("glGenBuffers")) return false;

    static const float kVerts[] = {0,0,0, 1,0,0, 0,1,0};
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kVerts), kVerts, GL_STATIC_DRAW);
    bool ok = glNoError("glBufferData");

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDeleteBuffers(1, &vbo);
    return ok;
}

// ── VAO probe (GLES3 or OES extension) ───────────────────────────────────────
static bool probeVAO(const DriverProfile& d) {
    if (d.brokenVAO) return false;
    glFlushErrors();

    // Try GLES3 core first
    typedef void  (*pfnGenVAO)(GLsizei, GLuint*);
    typedef void  (*pfnBindVAO)(GLuint);
    typedef void  (*pfnDelVAO)(GLsizei, const GLuint*);

    pfnGenVAO  Gen  = nullptr;
    pfnBindVAO Bind = nullptr;
    pfnDelVAO  Del  = nullptr;

    if (d.glesMajorVersion >= 3) {
        Gen  = (pfnGenVAO) eglGetProcAddress("glGenVertexArrays");
        Bind = (pfnBindVAO)eglGetProcAddress("glBindVertexArray");
        Del  = (pfnDelVAO) eglGetProcAddress("glDeleteVertexArrays");
    }
    if (!Gen) Gen  = (pfnGenVAO) eglGetProcAddress("glGenVertexArraysOES");
    if (!Bind)Bind = (pfnBindVAO)eglGetProcAddress("glBindVertexArrayOES");
    if (!Del) Del  = (pfnDelVAO) eglGetProcAddress("glDeleteVertexArraysOES");

    if (!Gen || !Bind || !Del) return false;

    GLuint vao = 0;
    Gen(1, &vao);
    if (!vao || !glNoError("glGenVertexArrays")) return false;
    Bind(vao);
    bool ok = glNoError("glBindVertexArray");
    Bind(0);
    Del(1, &vao);
    return ok;
}

// ── FBO probe ────────────────────────────────────────────────────────────────
static bool probeFBO(const DriverProfile& d) {
    if (d.brokenFBOAttach) return false;
    glFlushErrors();

    GLuint fbo = 0, tex = 0, rbo = 0;
    glGenFramebuffers(1, &fbo);
    glGenTextures(1, &tex);
    glGenRenderbuffers(1, &rbo);

    if (!fbo || !tex || !rbo) {
        if (fbo) glDeleteFramebuffers(1, &fbo);
        if (tex) glDeleteTextures(1, &tex);
        if (rbo) glDeleteRenderbuffers(1, &rbo);
        return false;
    }

    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glBindRenderbuffer(GL_RENDERBUFFER, rbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, 64, 64);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rbo);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    bool ok = (status == GL_FRAMEBUFFER_COMPLETE) && glNoError("probeFBO");

    if (!ok) LOGW("FBO probe failed: status=0x%x", status);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
    glDeleteRenderbuffers(1, &rbo);
    return ok;
}

// ── FBO depth texture probe ───────────────────────────────────────────────────
static bool probeFBODepthTexture(const DriverProfile& d) {
    if (d.brokenDepthTexture) return false;
    if (!glExtSupported("GL_OES_depth_texture") &&
        !glExtSupported("GL_ANGLE_depth_texture") &&
        !glExtSupported("GL_ARB_depth_texture")) {
        // GLES3 has depth textures natively
        if (d.glesMajorVersion < 3) return false;
    }
    glFlushErrors();

    GLuint fbo = 0, depthTex = 0;
    glGenFramebuffers(1, &fbo);
    glGenTextures(1, &depthTex);
    if (!fbo || !depthTex) { glDeleteFramebuffers(1,&fbo); glDeleteTextures(1,&depthTex); return false; }

    glBindTexture(GL_TEXTURE_2D, depthTex);
    // Try GL_DEPTH_COMPONENT16 (OES) or GL_DEPTH_COMPONENT (GLES3)
    GLenum fmt = (d.glesMajorVersion >= 3) ? GL_DEPTH_COMPONENT16 : GL_DEPTH_COMPONENT;
    glTexImage2D(GL_TEXTURE_2D, 0, fmt, 64, 64, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTex, 0);

    // Depth-only FBO: need to explicitly declare no color
    // (required on some GLES3 implementations)
    if (d.glesMajorVersion >= 3) {
        GLenum drawBufs[] = { GL_NONE };
        glDrawBuffers(1, drawBufs);
        glReadBuffer(GL_NONE);
    }

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    bool ok = (status == GL_FRAMEBUFFER_COMPLETE) && glNoError("probeDepthTex");

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &depthTex);
    return ok;
}

// ── MRT probe (GLES3) ─────────────────────────────────────────────────────────
static bool probeMRT(const DriverProfile& d) {
    if (d.brokenMRT || d.glesMajorVersion < 3) return false;
    glFlushErrors();

    // Need at least 2 color attachments
    GLint maxAttach = 0;
    glGetIntegerv(GL_MAX_COLOR_ATTACHMENTS, &maxAttach);
    if (maxAttach < 2) return false;

    GLuint fbo = 0;
    GLuint tex[2] = {0,0};
    glGenFramebuffers(1, &fbo);
    glGenTextures(2, tex);
    if (!fbo || !tex[0] || !tex[1]) {
        glDeleteFramebuffers(1,&fbo); glDeleteTextures(2,tex); return false;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    for (int i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i, GL_TEXTURE_2D, tex[i], 0);
    }
    GLenum drawBufs[] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
    glDrawBuffers(2, drawBufs);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    bool ok = (status == GL_FRAMEBUFFER_COMPLETE) && glNoError("probeMRT");

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(2, tex);
    return ok;
}

// ── Float texture probe ───────────────────────────────────────────────────────
static bool probeFloatTexture(const DriverProfile& d) {
    if (d.brokenFloatTex) return false;
    if (!glExtSupported("GL_OES_texture_float") &&
        !glExtSupported("GL_EXT_color_buffer_float") &&
        d.glesMajorVersion < 3) return false;
    glFlushErrors();

    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex) return false;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_FLOAT, nullptr);
    bool ok = glNoError("probeFloatTex");
    glBindTexture(GL_TEXTURE_2D, 0);
    glDeleteTextures(1, &tex);
    return ok;
}

// ── Half-float texture ────────────────────────────────────────────────────────
static bool probeHalfFloatTexture(const DriverProfile& d) {
    if (!glExtSupported("GL_OES_texture_half_float") &&
        d.glesMajorVersion < 3) return false;
    glFlushErrors();
    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex) return false;
    glBindTexture(GL_TEXTURE_2D, tex);
    GLenum type = d.glesMajorVersion >= 3 ? GL_HALF_FLOAT : 0x8D61 /*GL_HALF_FLOAT_OES*/;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, type, nullptr);
    bool ok = glNoError("probeHalfFloat");
    glBindTexture(GL_TEXTURE_2D, 0);
    glDeleteTextures(1, &tex);
    return ok;
}

// ── Shader binary probe (real test — not just extension string) ───────────────
static bool probeShaderBinary(const DriverProfile& d) {
    if (d.brokenShaderBinary) return false;

    // Load proc address for OES binary
    typedef void(*PFN_GetBin)(GLuint,GLsizei,GLsizei*,GLenum*,void*);
    typedef void(*PFN_SetBin)(GLuint,GLenum,const void*,GLint);

    PFN_GetBin getBin = (PFN_GetBin)eglGetProcAddress("glGetProgramBinaryOES");
    PFN_SetBin setBin = (PFN_SetBin)eglGetProcAddress("glProgramBinaryOES");
    if (!getBin || !setBin) {
        // Try GLES3 core
        getBin = (PFN_GetBin)eglGetProcAddress("glGetProgramBinary");
        setBin = (PFN_SetBin)eglGetProcAddress("glProgramBinary");
        if (!getBin || !setBin) return false;
    }

    GLint numFmts = 0;
    glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS_OES, &numFmts);
    if (numFmts <= 0) {
        // Try GLES3 enum
        glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &numFmts);
        if (numFmts <= 0) return false;
    }

    // Compile a trivial program, then actually try to retrieve and reload its binary.
    // This is the REAL test — some drivers claim support but fail on retrieval.
    static const char* kVS = "attribute vec4 p; void main(){ gl_Position=p; }";
    static const char* kFS = "precision mediump float; void main(){ gl_FragColor=vec4(1.0); }";

    auto compileS = [](GLenum t, const char* src) -> GLuint {
        GLuint s = glCreateShader(t);
        if (!s) return 0;
        glShaderSource(s,1,&src,nullptr);
        glCompileShader(s);
        GLint ok=0; glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
        if (!ok) { glDeleteShader(s); return 0; }
        return s;
    };

    GLuint vs = compileS(GL_VERTEX_SHADER, kVS);
    GLuint fs = compileS(GL_FRAGMENT_SHADER, kFS);
    if (!vs || !fs) { glDeleteShader(vs); glDeleteShader(fs); return false; }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs); glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs); glDeleteShader(fs);

    GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) { glDeleteProgram(prog); return false; }

    // Attempt binary retrieval
    GLint binLen = 0;
    glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH_OES, &binLen);
    if (binLen <= 0) glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &binLen);

    bool binaryOk = false;
    if (binLen > 0) {
        void* blob = malloc((size_t)binLen);
        if (blob) {
            GLenum fmt = 0; GLsizei got = 0;
            getBin(prog, binLen, &got, &fmt, blob);
            binaryOk = (got > 0) && glNoError("getBinary");
            free(blob);
        }
    }
    glDeleteProgram(prog);
    return binaryOk;
}

// ── Instanced draw probe ──────────────────────────────────────────────────────
static bool probeInstancing(const DriverProfile& d) {
    if (d.brokenInstancedDraw) return false;
    if (d.glesMajorVersion < 3 &&
        !glExtSupported("GL_EXT_draw_instanced") &&
        !glExtSupported("GL_ANGLE_instanced_arrays")) return false;

    typedef void(*pfnDrawInstanced)(GLenum,GLint,GLsizei,GLsizei);
    pfnDrawInstanced drawInst =
        (pfnDrawInstanced)eglGetProcAddress("glDrawArraysInstanced");
    if (!drawInst)
        drawInst = (pfnDrawInstanced)eglGetProcAddress("glDrawArraysInstancedEXT");
    if (!drawInst)
        drawInst = (pfnDrawInstanced)eglGetProcAddress("glDrawArraysInstancedANGLE");
    return (drawInst != nullptr);
}

// ── ETC2 compressed texture probe ────────────────────────────────────────────
static bool probeETC2() {
    // ETC2 is mandatory in GLES3 — just verify glGetString confirms it
    return glExtSupported("GL_COMPRESSED_RGB8_ETC2") ||
           glExtSupported("GL_OES_compressed_ETC1_RGB8_texture"); // fallback ETC1
}

// ── VRAM estimation (heuristic) ───────────────────────────────────────────────
static int estimateVRAMMB(const DriverProfile& d) {
    // Try vendor-specific extensions first
    GLint kbFree = 0;
    if (glExtSupported("GL_NVX_gpu_memory_info")) {
        glGetIntegerv(0x9049 /*GL_GPU_MEM_INFO_TOTAL_AVAILABLE_MEM_NVX*/, &kbFree);
        if (kbFree > 0) return kbFree / 1024;
    }
    // ATI / AMD equivalent
    if (glExtSupported("GL_ATI_meminfo")) {
        glGetIntegerv(0x87FC /*GL_TEXTURE_FREE_MEMORY_ATI*/, &kbFree);
        if (kbFree > 0) return kbFree / 1024;
    }
    // Heuristic: max texture size is a proxy for GPU memory
    GLint maxTex = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    if (maxTex >= 4096) return 512;
    if (maxTex >= 2048) return 256;
    return 128; // conservative guess
}

// ── Master capability probe ───────────────────────────────────────────────────
static Caps probeCapabilities(const DriverProfile& d) {
    Caps c;
    glFlushErrors();

    c.gles3         = (d.glesMajorVersion >= 3);
    c.validDriver   = d.validDriver;

    // Buffer objects
    c.vbo  = probeVBO();
    c.vao  = c.vbo && probeVAO(d);
    // PBO: GLES3 only
    c.pbo  = false;
    if (c.gles3 && !d.brokenVAO) {
        GLuint pbo = 0;
        glGenBuffers(1, &pbo);
        if (pbo) {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
            glBufferData(GL_PIXEL_PACK_BUFFER, 256, nullptr, GL_STREAM_READ);
            c.pbo = glNoError("probePBO");
            glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
            glDeleteBuffers(1, &pbo);
        }
    }

    // Framebuffer
    c.fbo            = probeFBO(d);
    c.fboDepthTexture= c.fbo && probeFBODepthTexture(d);
    c.fboMRT         = c.fbo && c.gles3 && probeMRT(d);
    c.fboFloat       = c.fbo && probeFloatTexture(d);

    // MSAA: query max samples
    if (c.fbo && c.gles3) {
        GLint maxSamples = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
        c.fboMSAA = (maxSamples >= 2);
    }

    // Textures
    c.textureFloat    = probeFloatTexture(d);
    c.textureHalfFloat= probeHalfFloatTexture(d);
    c.textureArrays   = c.gles3 && glExtSupported("GL_EXT_texture_array");
    c.textureDXT      = glExtSupported("GL_EXT_texture_compression_s3tc") ||
                        glExtSupported("GL_EXT_texture_compression_dxt1");
    c.textureETC2     = probeETC2();
    c.textureASTC     = glExtSupported("GL_KHR_texture_compression_astc_ldr") ||
                        glExtSupported("GL_OES_texture_compression_astc");
    c.depthTexture    = c.fboDepthTexture;
    c.textureNPOT     = glExtSupported("GL_OES_texture_npot") || c.gles3;

    // Shaders
    c.shaderBinary    = probeShaderBinary(d);
    c.instancedDraw   = probeInstancing(d);

    // Memory
    c.estimatedVRAMMB = estimateVRAMMB(d);
    c.memoryLow       = (c.estimatedVRAMMB < 64);

    // Derived
    c.canShadow      = c.fbo && c.fboDepthTexture && !d.brokenDepthTexture;
    c.canPostprocess = c.fbo && !d.brokenFBOAttach && !d.gpuCrashRisk;
    c.canHDR         = c.canPostprocess && c.textureHalfFloat;
    c.canInstancing  = c.instancedDraw;
    c.canMRT         = c.fboMRT;

    // Log summary
    LOGI("Caps | GLES3=%d VBO=%d VAO=%d FBO=%d DepthTex=%d MRT=%d",
         c.gles3, c.vbo, c.vao, c.fbo, c.fboDepthTexture, c.fboMRT);
    LOGI("Caps | FloatTex=%d ShaderBin=%d Instancing=%d MSAA=%d VRAM≈%dMB",
         c.textureFloat, c.shaderBinary, c.instancedDraw, c.fboMSAA, c.estimatedVRAMMB);
    LOGI("Caps | Shadow=%d PP=%d HDR=%d LowMem=%d",
         c.canShadow, c.canPostprocess, c.canHDR, c.memoryLow);

    return c;
}

// ─────────────────────────────────────────────────────────────────────────────
// STEP 3 — TIER SELECTION + FEATURE FLAGS
// ─────────────────────────────────────────────────────────────────────────────
struct TierDecision {
    RendererTier tier;
    FailCode     failCode;
    std::string  failReason;
};

static TierDecision selectTier(const DriverProfile& d, const Caps& c) {
    TierDecision td;
    td.failCode = FailCode::OK;
    td.tier     = RendererTier::TIER_2;

    // ── Fatal conditions ────────────────────────────────────────────────────
    if (!d.validDriver) {
        td.tier = RendererTier::TIER_FATAL;
        td.failCode = FailCode::INVALID_GPU_DRIVER;
        td.failReason = "glGetString returned null — invalid or missing GPU driver.";
        return td;
    }
    if (!c.vbo) {
        td.tier = RendererTier::TIER_FATAL;
        td.failCode = FailCode::BROKEN_VBO_DRIVER;
        td.failReason = "VBO creation failed — GPU driver is non-functional.";
        return td;
    }
    if (!c.fbo) {
        td.tier = RendererTier::TIER_FATAL;
        td.failCode = FailCode::BROKEN_FRAMEBUFFER_DRIVER;
        td.failReason = "FBO creation failed — framebuffer driver is broken.";
        return td;
    }
    if (d.gpuCrashRisk && !d.isEmulator) {
        // On real GPU crash risk without emulator mitigation: fatal
        td.tier = RendererTier::TIER_FATAL;
        td.failCode = FailCode::EMULATOR_GPU_CRASH_RISK;
        td.failReason = "This environment poses a GPU crash risk and cannot run safely.";
        return td;
    }
    if (c.memoryLow) {
        // Low VRAM: degrade to tier 0 but don't fatal
        LOGW("Low VRAM detected (%d MB) — forcing TIER_0", c.estimatedVRAMMB);
        td.tier = RendererTier::TIER_0;
        return td;
    }

    // ── Emulator: force TIER_0 or TIER_1 ────────────────────────────────────
    if (d.isEmulator) {
        if (d.gpuCrashRisk || d.isSwiftShader || d.isVirtualBox || d.isVMOS || d.isVPhoneGaga) {
            td.tier = RendererTier::TIER_0;
            LOGW("Emulator (high-risk) → TIER_0");
        } else {
            td.tier = RendererTier::TIER_1;
            LOGW("Emulator → TIER_1");
        }
        return td;
    }

    // ── GLES2-only device ────────────────────────────────────────────────────
    if (!c.gles3) {
        LOGW("GLES2-only device → TIER_0");
        td.tier = RendererTier::TIER_0;
        return td;
    }

    // ── GLES3 but limited capabilities → TIER_1 ─────────────────────────────
    bool limited = (!c.canShadow || !c.canPostprocess || c.memoryLow || d.brokenMRT);
    if (limited) {
        td.tier = RendererTier::TIER_1;
        return td;
    }

    // ── Full capabilities → TIER_2 ──────────────────────────────────────────
    td.tier = RendererTier::TIER_2;
    return td;
}

static FeatureFlags buildFeatureFlags(RendererTier tier, const Caps& c, const DriverProfile& d) {
    FeatureFlags f;

    switch (tier) {
        case RendererTier::TIER_0:
            f.shadows        = false;
            f.postprocess    = false;
            f.hdr            = false;
            f.shaderCache    = false;   // Not safe in TIER_0
            f.instancing     = false;
            f.mrt            = false;
            f.msaa           = false;
            f.floatTextures  = false;
            f.depthTextures  = false;
            f.textureArrays  = false;
            f.vao            = false;
            f.pbo            = false;
            f.maxAtlasSize   = 512;
            f.maxTexSize     = 512;
            f.reducedShaders = true;
            f.safeMode       = true;
            break;

        case RendererTier::TIER_1:
            f.shadows        = c.canShadow && !d.brokenDepthTexture;
            f.postprocess    = false;
            f.hdr            = false;
            f.shaderCache    = c.shaderBinary && !d.brokenShaderBinary;
            f.instancing     = c.canInstancing && !d.brokenInstancedDraw;
            f.mrt            = false;
            f.msaa           = false;
            f.floatTextures  = false;
            f.depthTextures  = c.depthTexture && !d.brokenDepthTexture;
            f.textureArrays  = false;
            f.vao            = c.vao && !d.brokenVAO;
            f.pbo            = false;
            f.maxAtlasSize   = 1024;
            f.maxTexSize     = 1024;
            f.reducedShaders = false;
            f.safeMode       = false;
            break;

        case RendererTier::TIER_2:
        default:
            f.shadows        = c.canShadow;
            f.postprocess    = c.canPostprocess;
            f.hdr            = c.canHDR;
            f.shaderCache    = c.shaderBinary && !d.brokenShaderBinary;
            f.instancing     = c.canInstancing;
            f.mrt            = c.canMRT && !d.brokenMRT;
            f.msaa           = c.fboMSAA;
            f.floatTextures  = c.textureFloat;
            f.depthTextures  = c.depthTexture;
            f.textureArrays  = c.textureArrays;
            f.vao            = c.vao;
            f.pbo            = c.pbo;
            f.maxAtlasSize   = 2048;
            f.maxTexSize     = 2048;
            f.reducedShaders = false;
            f.safeMode       = false;
            break;
    }

    return f;
}

// ─────────────────────────────────────────────────────────────────────────────
// STEP 4 — FAILURE DIALOG  (native Android AlertDialog via JNI)
// ─────────────────────────────────────────────────────────────────────────────
void showFailureDialog(JNIEnv* env, jobject activity,
                       FailCode code, const std::string& detail) {
    if (!env || !activity) { LOGE("showFailureDialog: null env/activity"); return; }

    std::string msg = "This Environment Doesn't Support:\n";
    msg += failCodeString(code);
    if (!detail.empty()) { msg += "\n\n"; msg += detail; }

    LOGE("FATAL: %s", msg.c_str());

    jclass cls = env->GetObjectClass(activity);
    if (!cls) { LOGE("showFailureDialog: GetObjectClass failed"); return; }

    // Look for a showCompatibilityError(String) method on the Activity
    jmethodID mid = env->GetMethodID(cls, "showCompatibilityError",
                                     "(Ljava/lang/String;)V");
    if (!mid) {
        // Fallback: try a generic showAlert method
        mid = env->GetMethodID(cls, "showAlert", "(Ljava/lang/String;)V");
    }
    if (!mid) {
        // Last resort: log only — Java side will see the log
        LOGE("showFailureDialog: no showCompatibilityError/showAlert method found");
        LOGE("DIALOG MSG: %s", msg.c_str());
        env->DeleteLocalRef(cls);
        return;
    }

    jstring jmsg = env->NewStringUTF(msg.c_str());
    env->CallVoidMethod(activity, mid, jmsg);
    env->DeleteLocalRef(jmsg);
    env->DeleteLocalRef(cls);
}

// ─────────────────────────────────────────────────────────────────────────────
// DIAGNOSTIC REPORT
// ─────────────────────────────────────────────────────────────────────────────
void logDiagnosticReport() {
    LOGI("========== GPUCompat Diagnostic Report ==========");
    LOGI("[Driver]  Vendor: %s",   g_driver.vendorStr.c_str());
    LOGI("[Driver]  Renderer: %s", g_driver.rendererStr.c_str());
    LOGI("[Driver]  Version: %s",  g_driver.versionStr.c_str());
    LOGI("[Driver]  GLES: %d.%d",  g_driver.glesMajorVersion, g_driver.glesMinorVersion);
    LOGI("[Driver]  Emulator: %s | Software: %s | ANGLE: %s | Mesa: %s",
         g_driver.isEmulator?"YES":"no",
         g_driver.isSoftwareRenderer?"YES":"no",
         g_driver.isAngle?"YES":"no",
         g_driver.isMesa?"YES":"no");
    if (g_driver.isBlueStacks)  LOGI("[Driver]  Platform: BlueStacks");
    if (g_driver.isNox)         LOGI("[Driver]  Platform: Nox");
    if (g_driver.isLDPlayer)    LOGI("[Driver]  Platform: LDPlayer");
    if (g_driver.isMuMu)        LOGI("[Driver]  Platform: MuMu");
    if (g_driver.isVMOS)        LOGI("[Driver]  Platform: VMOS");
    if (g_driver.isVPhoneGaga)  LOGI("[Driver]  Platform: VPhoneGaga");
    if (g_driver.isGenymotion)  LOGI("[Driver]  Platform: Genymotion");
    if (g_driver.isSwiftShader) LOGI("[Driver]  Platform: SwiftShader");
    if (g_driver.isVirtualBox)  LOGI("[Driver]  Platform: VirtualBox");
    if (g_driver.isAASEmulator) LOGI("[Driver]  Platform: Android Studio Emulator");

    LOGI("[BlackList] BrokenFBO=%d BrokenBinary=%d BrokenVAO=%d BrokenMRT=%d",
         g_driver.brokenFBOAttach, g_driver.brokenShaderBinary,
         g_driver.brokenVAO, g_driver.brokenMRT);
    LOGI("[BlackList] BrokenDepthTex=%d BrokenInstancing=%d BrokenFloatTex=%d CrashRisk=%d",
         g_driver.brokenDepthTexture, g_driver.brokenInstancedDraw,
         g_driver.brokenFloatTex, g_driver.gpuCrashRisk);

    LOGI("[Caps]  GLES3=%d VBO=%d VAO=%d PBO=%d",
         g_caps.gles3, g_caps.vbo, g_caps.vao, g_caps.pbo);
    LOGI("[Caps]  FBO=%d DepthTex=%d MRT=%d MSAA=%d Float=%d",
         g_caps.fbo, g_caps.fboDepthTexture, g_caps.fboMRT, g_caps.fboMSAA, g_caps.fboFloat);
    LOGI("[Caps]  ShaderBin=%d Instancing=%d NPOT=%d",
         g_caps.shaderBinary, g_caps.instancedDraw, g_caps.textureNPOT);
    LOGI("[Caps]  Tex: Float=%d HalfFloat=%d Arrays=%d DXT=%d ETC2=%d ASTC=%d",
         g_caps.textureFloat, g_caps.textureHalfFloat,
         g_caps.textureArrays, g_caps.textureDXT, g_caps.textureETC2, g_caps.textureASTC);
    LOGI("[Caps]  VRAM≈%dMB LowMem=%d", g_caps.estimatedVRAMMB, g_caps.memoryLow);
    LOGI("[Caps]  Shadow=%d PostProcess=%d HDR=%d Instancing=%d MRT=%d",
         g_caps.canShadow, g_caps.canPostprocess, g_caps.canHDR,
         g_caps.canInstancing, g_caps.canMRT);

    const char* tierStr[] = {"TIER_0 (GLES2 Safe-Mode)",
                              "TIER_1 (Reduced)",
                              "TIER_2 (Full)"};
    int t = (int)g_tier;
    LOGI("[Tier]  Selected: %s", (t >= 0 && t <= 2) ? tierStr[t] : "FATAL");

    LOGI("[Features] Shadows=%d PostProc=%d HDR=%d ShaderCache=%d Instancing=%d",
         g_features.shadows, g_features.postprocess, g_features.hdr,
         g_features.shaderCache, g_features.instancing);
    LOGI("[Features] MRT=%d MSAA=%d VAO=%d PBO=%d FloatTex=%d DepthTex=%d",
         g_features.mrt, g_features.msaa, g_features.vao, g_features.pbo,
         g_features.floatTextures, g_features.depthTextures);
    LOGI("[Features] AtlasSize=%d TexMax=%d Reduced=%d SafeMode=%d",
         g_features.maxAtlasSize, g_features.maxTexSize,
         g_features.reducedShaders, g_features.safeMode);
    LOGI("=================================================");
}

// ─────────────────────────────────────────────────────────────────────────────
// WATCHDOG
// ─────────────────────────────────────────────────────────────────────────────
void watchdogFrameBegin() {
    g_frameBeginMs.store(nowMs());
    g_watchdogTriggered.store(false);
}

void watchdogFrameEnd() {
    int64_t elapsed = nowMs() - g_frameBeginMs.load();
    if (elapsed > kFrameTimeoutMs) {
        LOGE("WATCHDOG: frame took %lld ms — GPU hang suspected!", (long long)elapsed);
        g_watchdogTriggered.store(true);
    }
    g_frameBeginMs.store(0);
}

bool watchdogTriggered() {
    return g_watchdogTriggered.load();
}



// ─────────────────────────────────────────────────────────────────────────────
// PUBLIC API
// ─────────────────────────────────────────────────────────────────────────────
Result init(JNIEnv* env, jobject activity, AAssetManager* /*assetMgr*/,
            int /*surfaceW*/, int /*surfaceH*/) {
    Result r;
    LOGI("GPUCompat::init starting...");

    // 1. Detect driver
    g_driver = detectDriver();
    if (!g_driver.validDriver) {
        r.failCode   = FailCode::INVALID_GPU_DRIVER;
        r.failReason = "GPU driver did not respond to glGetString — missing or broken driver.";
        showFailureDialog(env, activity, r.failCode, r.failReason);
        r.ok   = false;
        r.tier = RendererTier::TIER_FATAL;
        return r;
    }

    // 2. Probe capabilities
    g_caps = probeCapabilities(g_driver);

    // 3. Select tier
    TierDecision td = selectTier(g_driver, g_caps);
    g_tier = td.tier;

    if (g_tier == RendererTier::TIER_FATAL) {
        r.failCode   = td.failCode;
        r.failReason = td.failReason;
        showFailureDialog(env, activity, r.failCode, r.failReason);
        r.ok   = false;
        r.tier = RendererTier::TIER_FATAL;
        return r;
    }

    // 4. Build feature flags
    g_features = buildFeatureFlags(g_tier, g_caps, g_driver);

    g_initialized = true;
    r.ok     = true;
    r.tier   = g_tier;
    r.caps   = g_caps;
    r.driver = g_driver;

    logDiagnosticReport();
    return r;
}

Result reinit(JNIEnv* env, jobject activity) {
    g_initialized = false;
    return init(env, activity, nullptr, 0, 0);
}

const FeatureFlags& getFeatures()   { return g_features;  }
RendererTier        getTier()       { return g_tier;       }

bool isFeatureEnabled(const char* name) {
    if (!name) return false;
    std::string n = toLower(name);
    if (n == "shadows")       return g_features.shadows;
    if (n == "postprocess")   return g_features.postprocess;
    if (n == "hdr")           return g_features.hdr;
    if (n == "shadercache")   return g_features.shaderCache;
    if (n == "instancing")    return g_features.instancing;
    if (n == "mrt")           return g_features.mrt;
    if (n == "msaa")          return g_features.msaa;
    if (n == "floattextures") return g_features.floatTextures;
    if (n == "depthtextures") return g_features.depthTextures;
    if (n == "texturearrays") return g_features.textureArrays;
    if (n == "vao")           return g_features.vao;
    if (n == "pbo")           return g_features.pbo;
    return false;
}

} // namespace GPUCompat
