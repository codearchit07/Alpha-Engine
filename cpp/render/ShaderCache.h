#pragma once
#include <GLES2/gl2.h>
#include <string>
#include <unordered_map>
#include <android/log.h>

// ── ShaderProgram ─────────────────────────────────────────────────────────────
struct ShaderProgram {
    GLuint id       = 0;
    int    refCount = 0;
    bool   valid()  const { return id != 0; }
};

// ── ShaderCache ───────────────────────────────────────────────────────────────
// Shaders compile once and are reused across all instances that need them.
// Cache key = vertex_src + "|" + fragment_src (hash of combined source).
//
// Pipeline:
//   Request shader
//     ↓ check cache
//     ↓ compile only if not found
//     ↓ store compiled program
//     ↓ return same GLuint to all callers
// ─────────────────────────────────────────────────────────────────────────────

class ShaderCache {
public:
    static ShaderCache& get() { static ShaderCache inst; return inst; }

    // Get (or compile+cache) a program from inline GLSL source strings.
    // Returns nullptr on compile error.
    ShaderProgram* getShader(const char* vertSrc, const char* fragSrc);

    // Get by a named key — store your own source strings, look up by name.
    // First call registers the shader. Subsequent calls return cached entry.
    ShaderProgram* getShaderByKey(const std::string& key,
                                  const char* vertSrc, const char* fragSrc);

    // Release reference.  Program is NOT deleted (keep it for fast resume).
    void release(const std::string& key);

    // Recompile all cached shaders — call after GL context recreation.
    void recompileAll();

    // Destroy all compiled programs (on Engine::onDestroy).
    void destroyAll();

    int  count()    const { return (int)cache.size(); }

private:
    struct Entry {
        std::string    vertSrc, fragSrc;
        ShaderProgram  prog;
    };

    std::unordered_map<std::string, Entry> cache;

    GLuint compileShader(GLenum type, const char* src);
    GLuint linkProgram(GLuint vert, GLuint frag);
    std::string makeKey(const char* v, const char* f);

    ShaderProgram* compile(Entry& e);
};

#define SHADERS ShaderCache::get()
