#include "render/ShaderCache.h"
#include <android/log.h>
#include <functional>
#include <sstream>

#define TAG "ShaderCache"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

// ── Key generation ────────────────────────────────────────────────────────────
// Hash both source strings into a compact key so lookups are O(1).
std::string ShaderCache::makeKey(const char* v, const char* f) {
    // Simple djb2 hash of both strings concatenated
    auto hash = [](const char* s) -> size_t {
        size_t h = 5381;
        while(*s) h = ((h << 5) + h) + (unsigned char)(*s++);
        return h;
    };
    std::ostringstream ss;
    ss << hash(v) << "_" << hash(f);
    return ss.str();
}

// ── Shader compilation ────────────────────────────────────────────────────────
#include "compat/GLGuard.h"
#include "compat/SafeShaderCache.h"

GLuint ShaderCache::compileShader(GLenum type, const char* src) {
    return GLGuard::safeCompileShader(type, src, "ShaderCache");
}

GLuint ShaderCache::linkProgram(GLuint vert, GLuint frag) {
    // safeLinkProgram owns vert/frag and deletes them regardless of outcome.
    return GLGuard::safeLinkProgram(vert, frag, "ShaderCache");
}

ShaderProgram* ShaderCache::compile(Entry& e) {
    GLuint vert = compileShader(GL_VERTEX_SHADER,   e.vertSrc.c_str());
    GLuint frag = compileShader(GL_FRAGMENT_SHADER, e.fragSrc.c_str());
    if(!vert || !frag) {
        if(vert) glDeleteShader(vert);
        if(frag) glDeleteShader(frag);
        return nullptr;
    }
    e.prog.id = linkProgram(vert, frag);
    if(e.prog.id) {
        e.prog.refCount = 1;
        LOGI("Compiled program id=%u", e.prog.id);
    }
    return e.prog.id ? &e.prog : nullptr;
}

// ── Public API ────────────────────────────────────────────────────────────────
ShaderProgram* ShaderCache::getShader(const char* vertSrc, const char* fragSrc) {
    std::string key = makeKey(vertSrc, fragSrc);
    return getShaderByKey(key, vertSrc, fragSrc);
}

ShaderProgram* ShaderCache::getShaderByKey(const std::string& key,
                                            const char* vertSrc,
                                            const char* fragSrc) {
    auto it = cache.find(key);
    if(it != cache.end()) {
        it->second.prog.refCount++;
        return &it->second.prog;  // already compiled — reuse
    }
    // Not in cache — compile now
    Entry& e = cache[key];
    e.vertSrc = vertSrc;
    e.fragSrc = fragSrc;
    return compile(e);
}

void ShaderCache::release(const std::string& key) {
    auto it = cache.find(key);
    if(it != cache.end()) {
        it->second.prog.refCount--;
        // We intentionally do NOT delete the program — keep it for instant resume.
    }
}

void ShaderCache::recompileAll() {
    // Called after GL context recreation.  All existing program IDs are
    // invalid — recompile every entry from stored source strings.
    LOGI("Recompiling %d cached shaders...", (int)cache.size());
    for(auto& [key, entry] : cache) {
        if(entry.prog.id) glDeleteProgram(entry.prog.id);
        entry.prog.id = 0;
        compile(entry);
    }
}

void ShaderCache::destroyAll() {
    for(auto& [key, entry] : cache)
        if(entry.prog.id) glDeleteProgram(entry.prog.id);
    cache.clear();
}
