#pragma once
#include <GLES2/gl2.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <android/asset_manager.h>

// ── TextureEntry ──────────────────────────────────────────────────────────────
struct TextureEntry {
    GLuint        id       = 0;     // GL texture object
    int           width    = 0;
    int           height   = 0;
    int           refCount = 0;
    std::string   path;
    size_t        byteSize = 0;     // CPU bytes (after decode, before upload)

    // Raw RGBA pixel data kept in RAM for GL context re-upload after resume.
    // On low-end devices with little RAM, set keepPixels=false to free after upload.
    std::vector<unsigned char> pixels;
    bool keepPixels = true;

    bool valid() const { return id != 0; }
};

// ── TextureCache ──────────────────────────────────────────────────────────────
// Central texture cache.  PNG files are decoded once and uploaded to GL.
// Reference counting prevents duplicate loads.
// On GL context loss (Android onPause on some devices), textures are re-uploaded
// from the kept pixel data without re-reading the APK.
//
// Architecture:
//   TextureCache
//    ├─ path → TextureEntry  (by file path)
//    └─ id   → TextureEntry* (by GL id, for reverse lookup)
// ─────────────────────────────────────────────────────────────────────────────

class TextureCache {
public:
    static TextureCache& get() { static TextureCache inst; return inst; }

    // Load from APK assets (lazy — won't double-load)
    TextureEntry* load(const char* path, AAssetManager* mgr);

    // Register an externally-uploaded texture (e.g. from GLTF inline images)
    // so that reuploadAll() can restore it after GL context loss.
    // diskKey must be the same key passed to AssetCache_saveImage so that
    // reuploadAll() can reload pixels from the .img disk cache.
    // Does NOT upload to GL — the caller already holds a valid id.
    TextureEntry* registerExternal(const char* diskKey, GLuint id, int w, int h);

    // Get already-loaded texture (nullptr if not loaded)
    TextureEntry* get(const char* path);

    // Get by GL id
    TextureEntry* getById(GLuint id);

    // Decrement ref-count.  Entry is NOT deleted (stays cached for reuse).
    void release(const char* path);


    // Re-upload all textures to GPU — call after GL context recreation
    void reuploadAll();

    // Free all CPU + GPU memory (Engine::onDestroy)
    void destroyAll();

    size_t totalMemoryBytes() const;
    int    count()            const { return (int)cache.size(); }

private:
    std::unordered_map<std::string, TextureEntry> cache;

    GLuint uploadToGL(const std::vector<unsigned char>& px, int w, int h);
    GLuint uploadToGL(const unsigned char* px, int w, int h);  // raw pointer overload
    bool   decodePNG(const void* data, size_t sz,
                     std::vector<unsigned char>& out, int& w, int& h);
};

#define TEXTURES TextureCache::get()
