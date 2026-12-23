// =============================================================================
// engine/compat/SafeShaderCache.cpp  —  Crash-safe Shader Pipeline
// =============================================================================

#include "SafeShaderCache.h"
#include "GLGuard.h"
#include "io/FileSystem.h"
#include "io/AtomicFile.h"
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <android/log.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <unordered_map>
#include <string>

#define TAG  "SafeShaderCache"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGW(...) Log_write(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

namespace SafeShaderCache {

// ─────────────────────────────────────────────────────────────────────────────
// Minimal fallback shaders (Tier-0 safe-mode)
// ─────────────────────────────────────────────────────────────────────────────
static const char* kFallbackVS = R"GLSL(
attribute vec4 a_position;
uniform   mat4 u_mvp;
void main() {
    gl_Position = u_mvp * a_position;
}
)GLSL";

static const char* kFallbackFS = R"GLSL(
precision mediump float;
uniform vec4 u_color;
void main() {
    gl_FragColor = u_color;
}
)GLSL";

const char* getFallbackVertSrc() { return kFallbackVS; }
const char* getFallbackFragSrc() { return kFallbackFS; }

// ─────────────────────────────────────────────────────────────────────────────
// Binary program extension function pointers
// ─────────────────────────────────────────────────────────────────────────────
typedef void(*PFN_GetProgramBin)(GLuint, GLsizei, GLsizei*, GLenum*, void*);
typedef void(*PFN_SetProgramBin)(GLuint, GLenum, const void*, GLint);

static PFN_GetProgramBin s_getBin = nullptr;
static PFN_SetProgramBin s_setBin = nullptr;
static bool              s_binaryEnabled  = false;
static bool              s_compilerBroken = false;
static char              s_cacheDir[512]  = {};

// ─────────────────────────────────────────────────────────────────────────────
// In-memory program table
// ─────────────────────────────────────────────────────────────────────────────
struct Entry {
    GLuint      prog     = 0;
    bool        fromDisk = false;
};
static std::unordered_map<uint64_t, Entry> s_cache;

// ─────────────────────────────────────────────────────────────────────────────
// Helpers
// ─────────────────────────────────────────────────────────────────────────────
static uint64_t hashSources(const char* vs, const char* fs) {
    // FNV-1a 64-bit
    auto fnv = [](const char* s) -> uint64_t {
        uint64_t h = 14695981039346656037ULL;
        for (; *s; s++) { h ^= (uint8_t)*s; h *= 1099511628211ULL; }
        return h;
    };
    return fnv(vs) ^ (fnv(fs) * 0x9e3779b97f4a7c15ULL);
}

static void buildPath(char* out, size_t sz, uint64_t key) {
    snprintf(out, sz, "%s/%016llx.bin", s_cacheDir, (unsigned long long)key);
}

static bool fileValid(const char* p) {
    struct stat st;
    return stat(p, &st) == 0 && st.st_size > 16;
}

static void mkdirSafe(const char* path) {
    char tmp[512]; strncpy(tmp, path, sizeof(tmp)-1); tmp[sizeof(tmp)-1] = '\0';
    for (char* p = tmp+1; *p; p++) {
        if (*p == '/') { *p='\0'; mkdir(tmp, 0777); chmod(tmp, 0777); *p='/'; }
    }
    mkdir(tmp, 0777); chmod(tmp, 0777);
}

// ─────────────────────────────────────────────────────────────────────────────
// Binary file format
// ─────────────────────────────────────────────────────────────────────────────
#pragma pack(push, 1)
struct BinHeader {
    uint32_t magic;     // 'SSHD'
    uint32_t version;   // bump to invalidate stale cache
    GLenum   format;
    uint32_t dataSize;
};
#pragma pack(pop)
static constexpr uint32_t kMagic   = 0x53534844u; // 'SSHD'
static constexpr uint32_t kVersion = 3u;

// ─────────────────────────────────────────────────────────────────────────────
// Save binary to disk
// ─────────────────────────────────────────────────────────────────────────────
static bool saveBinary(const char* path, GLuint prog) {
    if (!s_binaryEnabled || !s_getBin) return false;
    GLint binLen = 0;
    glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH_OES, &binLen);
    if (binLen <= 0) glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &binLen);
    if (binLen <= 0) return false;

    void* blob = malloc((size_t)binLen);
    if (!blob) return false;

    GLenum fmt = 0; GLsizei got = 0;
    s_getBin(prog, binLen, &got, &fmt, blob);

    if (got <= 0) { free(blob); LOGW("getBin returned 0 bytes"); return false; }

    AtomicFile::Writer w;   // temp file + rename (see io/AtomicFile.h)
    if (!AtomicFile::open(path, w)) { free(blob); LOGE("Could not create temp file for '%s'", path); return false; }

    BinHeader hdr = { kMagic, kVersion, fmt, (uint32_t)got };
    bool ok = (fwrite(&hdr, sizeof(hdr), 1, w.f) == 1) &&
              (fwrite(blob, 1, (size_t)got, w.f) == (size_t)got);
    ok = AtomicFile::commit(w, ok);
    free(blob);

    if (ok) LOGI("Saved binary '%s' (%d bytes)", path, got);
    else    LOGE("Binary write failed '%s'", path);
    return ok;
}

// ─────────────────────────────────────────────────────────────────────────────
// Load binary from disk
// ─────────────────────────────────────────────────────────────────────────────
static GLuint loadBinary(const char* path) {
    if (!s_binaryEnabled || !s_setBin) return 0;

    FILE* f = FileSystem::openRawForRead(path);
    if (!f) return 0;

    BinHeader hdr;
    if (fread(&hdr, sizeof(hdr), 1, f) != 1 ||
        hdr.magic   != kMagic   ||
        hdr.version != kVersion ||
        hdr.dataSize == 0) {
        fclose(f); remove(path); return 0;
    }

    void* blob = malloc(hdr.dataSize);
    if (!blob) { fclose(f); return 0; }

    if (fread(blob, 1, hdr.dataSize, f) != hdr.dataSize) {
        free(blob); fclose(f); remove(path); return 0;
    }
    fclose(f);

    GLuint prog = glCreateProgram();
    s_setBin(prog, hdr.format, blob, (GLint)hdr.dataSize);
    free(blob);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        LOGE("Binary link failed (driver changed?) — removing '%s'", path);
        glDeleteProgram(prog);
        remove(path);
        return 0;
    }
    return prog;
}

// ─────────────────────────────────────────────────────────────────────────────
// Source compile with broken-compiler detection
// ─────────────────────────────────────────────────────────────────────────────
static GLuint compileFromSource(const char* vs, const char* fs,
                                const char* debugName, bool* outBrokenCompiler = nullptr) {
    GLGuard::flushErrors();

    GLuint vsh = GLGuard::safeCompileShader(GL_VERTEX_SHADER,   vs, debugName);
    GLuint fsh = GLGuard::safeCompileShader(GL_FRAGMENT_SHADER, fs, debugName);

    if (!vsh || !fsh) {
        // Compiler returned 0 on a trivial shader? Mark as broken.
        if (outBrokenCompiler) {
            // Test with the simplest possible shader
            static const char* kMinVS = "attribute vec4 p;void main(){gl_Position=p;}";
            static const char* kMinFS = "precision lowp float;void main(){gl_FragColor=vec4(1.0);}";
            GLuint mv = GLGuard::safeCompileShader(GL_VERTEX_SHADER,   kMinVS, "minVS");
            GLuint mf = GLGuard::safeCompileShader(GL_FRAGMENT_SHADER, kMinFS, "minFS");
            *outBrokenCompiler = (!mv && !mf); // both fail = compiler broken
            if (mv) glDeleteShader(mv);
            if (mf) glDeleteShader(mf);
        }
        if (vsh) glDeleteShader(vsh);
        if (fsh) glDeleteShader(fsh);
        return 0;
    }

    GLuint prog = GLGuard::safeLinkProgram(vsh, fsh, debugName);
    // safeLinkProgram already deleted vsh/fsh
    return prog;
}

// ─────────────────────────────────────────────────────────────────────────────
// Public API
// ─────────────────────────────────────────────────────────────────────────────
void init(const char* basePath, bool binaryEnabled) {
    s_binaryEnabled  = binaryEnabled;
    s_compilerBroken = false;

    // Load proc addresses
    s_getBin = (PFN_GetProgramBin)eglGetProcAddress("glGetProgramBinaryOES");
    s_setBin = (PFN_SetProgramBin)eglGetProcAddress("glProgramBinaryOES");
    if (!s_getBin) s_getBin = (PFN_GetProgramBin)eglGetProcAddress("glGetProgramBinary");
    if (!s_setBin) s_setBin = (PFN_SetProgramBin)eglGetProcAddress("glProgramBinary");

    if (!s_getBin || !s_setBin) {
        LOGW("Binary program extensions unavailable — source compile mode");
        s_binaryEnabled = false;
    }

    if (s_binaryEnabled) {
        snprintf(s_cacheDir, sizeof(s_cacheDir), "%s/cache/ShaderCache", basePath);
        mkdirSafe(s_cacheDir);
        LOGI("Init: binary cache dir = %s", s_cacheDir);
    } else {
        LOGI("Init: source-compile mode (no disk cache)");
    }

    s_cache.clear();
}

void destroy() {
    for (auto& [key, e] : s_cache) GLGuard::safeDeleteProgram(e.prog);
    s_cache.clear();
    LOGI("Destroyed");
}

ShaderResult getProgram(const char* vertSrc, const char* fragSrc,
                        const char* debugName) {
    ShaderResult result;

    if (!vertSrc || !fragSrc) {
        LOGE("getProgram: null source [%s]", debugName ? debugName : "?");
        return result;
    }

    const uint64_t key = hashSources(vertSrc, fragSrc);

    // 1. In-memory hit
    auto it = s_cache.find(key);
    if (it != s_cache.end() && it->second.prog) {
        result.prog      = it->second.prog;
        result.fromCache = it->second.fromDisk;
        return result;
    }

    GLuint prog = 0;

    // 2. Disk binary hit
    if (s_binaryEnabled) {
        char path[600]; buildPath(path, sizeof(path), key);
        if (fileValid(path)) {
            prog = loadBinary(path);
            if (prog) {
                LOGI("DISK HIT [%s]", debugName ? debugName : "?");
                result.fromCache = true;
            }
        }
    }

    // 3. Source compile (with up to 2 retries on transient failure)
    if (!prog) {
        for (int attempt = 0; attempt < 2 && !prog; attempt++) {
            bool broken = false;
            prog = compileFromSource(vertSrc, fragSrc, debugName, &broken);
            if (broken) {
                s_compilerBroken = true;
                LOGE("Shader compiler is BROKEN — falling back to minimal shaders");
                // Compile fallback instead
                prog = compileFromSource(kFallbackVS, kFallbackFS, "FALLBACK", nullptr);
                result.fallback = true;
                break;
            }
            if (!prog && attempt == 0) {
                LOGW("Compile attempt 1 failed for [%s], retrying...", debugName ? debugName : "?");
            }
        }
    }

    if (!prog) {
        LOGE("TOTAL COMPILE FAILURE [%s]", debugName ? debugName : "?");
        return result;
    }

    // 4. Save binary to disk
    if (s_binaryEnabled && !result.fromCache && !result.fallback) {
        char path[600]; buildPath(path, sizeof(path), key);
        saveBinary(path, prog);
    }

    // 5. Store in memory
    s_cache[key] = { prog, result.fromCache };
    result.prog  = prog;
    return result;
}

void onContextLost() {
    LOGI("Context lost — clearing %d in-memory programs (disk cache intact)",
         (int)s_cache.size());
    for (auto& [key, e] : s_cache) e.prog = 0; // handles are invalid after context loss
    s_cache.clear();
}


bool isCompilerBroken() { return s_compilerBroken; }

} // namespace SafeShaderCache
