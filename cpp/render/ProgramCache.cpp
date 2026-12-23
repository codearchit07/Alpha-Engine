// =============================================================================
// engine/ProgramCache.cpp  —  GL program binary disk cache
// =============================================================================
// KEY FIX: glGetProgramBinaryOES / glProgramBinaryOES are OES extensions on
// Android — loaded at runtime via eglGetProcAddress().
//
// CACHE BEHAVIOUR:
//   First launch  → compile from GLSL, save binary to disk
//   Every launch after → load binary from disk (zero compile cost)
//   GL context loss   → ProgramCache_reloadAfterContextLoss() — disk NOT wiped
//   ProgramCache_invalidateAll() is a deliberate wipe (source-change deploys only)
//
// VISIBILITY:
//   Directories and files are chmod'd 0777/0666 so they appear in file managers
//   and adb pull on external storage (Android 10+ scoped-storage paths).
// =============================================================================

#include "render/ProgramCache.h"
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
#include <dirent.h>
#include <errno.h>

#define PC_TAG  "ProgramCache"
#define PC_LOGI(...) __android_log_print(ANDROID_LOG_INFO,  PC_TAG, __VA_ARGS__)
#define PC_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, PC_TAG, __VA_ARGS__)

// =============================================================================
// OES extension function pointers
// =============================================================================
typedef void  (*PFN_GetProgramBinaryOES)(GLuint, GLsizei, GLsizei*, GLenum*, void*);
typedef void  (*PFN_ProgramBinaryOES)   (GLuint, GLenum,  const void*, GLint);

static PFN_GetProgramBinaryOES fn_GetProgramBinaryOES = nullptr;
static PFN_ProgramBinaryOES    fn_ProgramBinaryOES    = nullptr;
static bool                    g_oesAvailable         = false;

// =============================================================================
// State
// =============================================================================
static char g_cacheDir[512] = "";

static constexpr int kMaxEntries = 64;
struct Entry { uint64_t key; GLuint prog; };
static Entry g_entries[kMaxEntries];
static int   g_entryCount = 0;

static ProgramCacheStats g_stats = {0, 0, 0};

// =============================================================================
// Helpers
// =============================================================================

// Create directory tree, then chmod every component 0777 so the directory
// is visible (not silently private) on external storage.
// Android's umask often strips permissions from mkdir() — explicit chmod fixes it.
static void mkdirp_public(const char* path) {
    char tmp[512];
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';

    for (char* p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0777);
            chmod(tmp, 0777);
            *p = '/';
        }
    }
    mkdir(tmp, 0777);
    chmod(tmp, 0777);
}

static uint64_t fnv64(const char* s) {
    uint64_t h = 14695981039346656037ULL;
    for (; *s; s++) { h ^= (uint8_t)*s; h *= 1099511628211ULL; }
    return h;
}
static uint64_t hashSources(const char* v, const char* f) {
    return fnv64(v) ^ (fnv64(f) * 0x9e3779b97f4a7c15ULL);
}

static bool fileValid(const char* p) {
    struct stat st;
    return stat(p, &st) == 0 && st.st_size > (long)(sizeof(uint32_t) * 4);
}
static void buildPath(char* out, size_t sz, uint64_t key) {
    snprintf(out, sz, "%s/%016llx.bin", g_cacheDir, (unsigned long long)key);
}

// =============================================================================
// Binary file format
// =============================================================================
#pragma pack(push, 1)
struct BinHeader { uint32_t magic, version, glFormat, dataSize; };
#pragma pack(pop)
static constexpr uint32_t kMagic   = 0x50524742u;  // 'PRGB'
static constexpr uint32_t kVersion = 2u;            // bump invalidates old stale files

// =============================================================================
// Save
// =============================================================================
static bool saveBinary(const char* path, GLuint prog) {
    if (!g_oesAvailable) return false;

    GLint binLen = 0;
    glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH_OES, &binLen);
    if (binLen <= 0) return false;

    void* blob = malloc((size_t)binLen);
    if (!blob) return false;

    GLenum fmt = 0;
    fn_GetProgramBinaryOES(prog, binLen, nullptr, &fmt, blob);

    AtomicFile::Writer w;   // temp file + rename: a reader or a crash never sees a partial binary
    if (!AtomicFile::open(path, w)) {
        free(blob);
        PC_LOGE("Could not create temp file for '%s'", path);
        return false;
    }

    BinHeader hdr = { kMagic, kVersion, (uint32_t)fmt, (uint32_t)binLen };
    bool ok = (fwrite(&hdr,  sizeof(hdr), 1,             w.f) == 1) &&
              (fwrite(blob,  1, (size_t)binLen,           w.f) == (size_t)binLen);
    ok = AtomicFile::commit(w, ok);   // closes, sets 0666, renames over 'path'; on failure an existing file stays intact
    free(blob);

    if (ok) PC_LOGI("Saved binary '%s' (%d bytes)", path, binLen);
    else    PC_LOGE("Write failed '%s'", path);
    return ok;
}

// =============================================================================
// Load
// =============================================================================
static GLuint loadBinary(const char* path) {
    if (!g_oesAvailable) return 0;

    FILE* f = FileSystem::openRawForRead(path);
    if (!f) return 0;

    BinHeader hdr;
    if (fread(&hdr, sizeof(hdr), 1, f) != 1 ||
        hdr.magic   != kMagic    ||
        hdr.version != kVersion  ||
        hdr.dataSize == 0) {
        fclose(f);          // close before remove
        remove(path);       // wrong version or corrupt — will recompile
        return 0;
    }

    void* blob = malloc(hdr.dataSize);
    if (!blob) { fclose(f); return 0; }

    if (fread(blob, 1, hdr.dataSize, f) != hdr.dataSize) {
        free(blob);
        fclose(f);          // close before remove
        remove(path);
        return 0;
    }
    fclose(f);              // close as soon as read is done

    GLuint prog = glCreateProgram();
    fn_ProgramBinaryOES(prog, (GLenum)hdr.glFormat, blob, (GLint)hdr.dataSize);
    free(blob);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        PC_LOGE("Binary link failed (driver changed?) — removing '%s'", path);
        glDeleteProgram(prog);
        remove(path);       // will recompile and re-save next call
        return 0;
    }
    return prog;
}

// =============================================================================
// Compile from GLSL (first launch fallback)
// =============================================================================
static GLuint compileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetShaderInfoLog(sh, sizeof(log), nullptr, log);
        PC_LOGE("Compile error [%s]:\n%s",
                type == GL_VERTEX_SHADER ? "VERT" : "FRAG", log);
        glDeleteShader(sh); return 0;
    }
    return sh;
}

static GLuint compileAndLink(const char* vs, const char* fs, const char* name) {
    GLuint v = compileShader(GL_VERTEX_SHADER,   vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) { glDeleteShader(v); glDeleteShader(f); return 0; }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, v); glAttachShader(prog, f);
    // The renderer relies on these three slots (DrawCalls / SceneVariants / the prepass): pin them instead of trusting the linker's choice,
    // which depends on declaration order and on which attributes a source uses. A name a shader does not declare is simply ignored.
    glBindAttribLocation(prog, 0, "aPos");
    glBindAttribLocation(prog, 1, "aNorm");
    glBindAttribLocation(prog, 2, "aUV");
    glLinkProgram(prog);
    glDeleteShader(v); glDeleteShader(f);

    GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        PC_LOGE("Link error [%s]:\n%s", name, log);
        glDeleteProgram(prog); return 0;
    }
    PC_LOGI("Compiled [%s]", name);
    return prog;
}

// =============================================================================
// Public API
// =============================================================================
void ProgramCache_init(const char* basePath) {
    fn_GetProgramBinaryOES = (PFN_GetProgramBinaryOES)
        eglGetProcAddress("glGetProgramBinaryOES");
    fn_ProgramBinaryOES    = (PFN_ProgramBinaryOES)
        eglGetProcAddress("glProgramBinaryOES");

    GLint numFmts = 0;
    glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS_OES, &numFmts);

    g_oesAvailable = (fn_GetProgramBinaryOES != nullptr) &&
                     (fn_ProgramBinaryOES    != nullptr) &&
                     (numFmts > 0);

    if (g_oesAvailable) {
        PC_LOGI("GL_OES_get_program_binary available (%d formats)", numFmts);
    } else {
        PC_LOGI("GL_OES_get_program_binary NOT available — compiling from source each launch");
    }

    snprintf(g_cacheDir, sizeof(g_cacheDir), "%s/cache/ShaderCache", basePath);
    mkdirp_public(g_cacheDir);
    PC_LOGI("Cache dir: %s", g_cacheDir);
}

#include "compat/CompatRenderer.h"

// GLuint ProgramCache_getProgram(const char* vertSrc, const char* fragSrc,
                                // const char* debugName) {
    // // If compat layer disabled binary cache (emulator / known broken driver),
    // // skip disk lookup entirely and go straight to source compile.
    // if (!CompatRenderer::isEnabled("shaderCache")) {
        // return compileAndLink(vertSrc, fragSrc, debugName);
    // }
    // // ... rest of original ProgramCache_getProgram unchanged
// }

GLuint ProgramCache_getProgram(const char* vertSrc, const char* fragSrc,
                                const char* debugName)
{
    if (!CompatRenderer::isEnabled("shaderCache")) {
        return compileAndLink(vertSrc, fragSrc, debugName);
    }
    
    const uint64_t key = hashSources(vertSrc, fragSrc);

    // 1. In-memory table (hot path)
    for (int i = 0; i < g_entryCount; i++)
        if (g_entries[i].key == key) return g_entries[i].prog;

    GLuint prog = 0;

    // 2. Disk cache hit
    if (g_oesAvailable) {
        char path[600]; buildPath(path, sizeof(path), key);
        if (fileValid(path)) {
            prog = loadBinary(path);
            if (prog) {
                PC_LOGI("HIT  [%s]", debugName);
                g_stats.hits++;
            }
        }
    }

    // 3. First-time compile (miss)
    if (!prog) {
        prog = compileAndLink(vertSrc, fragSrc, debugName);
        if (!prog) { g_stats.errors++; return 0; }
        g_stats.misses++;
        if (g_oesAvailable) {
            char path[600]; buildPath(path, sizeof(path), key);
            saveBinary(path, prog);
        }
    }

    // 4. Store in-memory
    if (g_entryCount < kMaxEntries)
        g_entries[g_entryCount++] = { key, prog };

    return prog;
}

// Called from reinit() / GL context loss — reload from disk, NEVER wipe cache.
//
// BUG FIX: this used to call glDeleteProgram(g_entries[i].prog) here. That is
// wrong — by the time this runs, the EGL context that owned those program
// handles has already been destroyed (that's *why* we're reloading). The
// handle numbers in g_entries are not valid names in the new context, so
// deleting them is undefined behaviour: on some GPU drivers it's a silent
// no-op, on others it raises GL errors that trip the render watchdog, and on
// others it can corrupt/delete an unrelated object that the new context has
// already allocated with the same (reused) integer name — which is how a
// freshly-uploaded texture or VBO for some other object can vanish right
// after a context-recreating resume, producing corrupted geometry. This is
// the same class of bug fixed in Batch::init() and TextureCache::reuploadAll().
//
// The context loss itself already freed these objects at the driver level;
// we only need to forget the stale numbers so the next getProgram() call
// treats them as cache misses and reloads from disk / recompiles.
void ProgramCache_reloadAfterContextLoss() {
    PC_LOGI("Context loss — invalidating %d in-memory programs (disk cache intact)", g_entryCount);
    for (int i = 0; i < g_entryCount; i++) {
        g_entries[i].prog = 0;
    }
    g_entryCount = 0;
    // Next ProgramCache_getProgram() call will hit disk — no recompile needed.
}

// Wipe disk cache entirely — call only when shader source has actually changed.
void ProgramCache_invalidateAll() {
    DIR* dir = opendir(g_cacheDir);
    if (dir) {
        struct dirent* ent;
        char path[600];
        while ((ent = readdir(dir)) != nullptr) {
            const char* name = ent->d_name;
            size_t len = strlen(name);
            if (len > 4 && strcmp(name + len - 4, ".bin") == 0) {
                snprintf(path, sizeof(path), "%s/%s", g_cacheDir, name);
                remove(path);
            }
        }
        closedir(dir);
    }
    PC_LOGI("Cache invalidated (all .bin files removed)");
}

void ProgramCache_destroy() {
    for (int i = 0; i < g_entryCount; i++)
        if (g_entries[i].prog) glDeleteProgram(g_entries[i].prog);
    g_entryCount = 0;
    memset(g_entries, 0, sizeof(g_entries));
    PC_LOGI("Destroyed — hits=%d misses=%d errors=%d",
            g_stats.hits, g_stats.misses, g_stats.errors);
    g_stats = {0, 0, 0};
}

