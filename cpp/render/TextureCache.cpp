// =============================================================================
// engine/TextureCache.cpp
// =============================================================================
// Cache tiers:
//   1. In-session RAM  — same run, zero I/O
//   2. Disk (.img)     — decoded pixels from previous launch, loaded via AssetCache
//   3. APK decode      — first ever launch; saves to disk after decode
//
// KEY FIX (texture missing after OBJ cache reload):
//   API_loadOBJMesh stores the bare texture filename (e.g. "soldier.png") in
//   CachedMat.texFile.  On cache-reload it calls API_loadTexture("soldier.png").
//   API_loadTexture strips path separators and calls TEXTURES.load("soldier.png").
//   TextureCache::load() now uses the exact name passed as the cache key —
//   no further stripping — so disk lookup and RAM lookup always match.
//
// KEY FIX (OPPO Android 14 / Mali-G76 crash — stbi NEON JPEG):
//   stbi ARM64 NEON JPEG resampler leaves stbi__resample.hs_kernel = NULL
//   for certain JPEG subsampling configurations (e.g. skyBox.jpeg 4:2:0).
//   The scalar fallback is never reached; BLR to NULL -> SIGSEGV pc=0.
//   Fix: #define STBI_NO_SIMD — forces scalar decode on all devices.
//   Perf impact: ~2-3x slower first decode; irrelevant after disk cache.
//
// KEY FIX (VPhoneGaga / VMOS crash — AAsset_getBuffer):
//   AAsset_getBuffer() hard-crashes on VPhoneGaga (Android 7.1 virtual devices)
//   instead of returning NULL.  The AAsset struct returned by those drivers has
//   a zeroed internal function-pointer table; calling AAsset_getBuffer invokes
//   a null pointer → SIGSEGV pc=0 before the null-check can run.
//   Fix: open assets with AASSET_MODE_STREAMING (never triggers buffer-map),
//   then always read via AAsset_read().  AAsset_getBuffer is never called.
// =============================================================================

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
// Disable NEON SIMD in stbi: the ARM64 NEON JPEG resampler has uninitialized
// function pointers (stbi__resample.hs_kernel = NULL) for certain JPEG files,
// causing SIGSEGV pc=0 on real devices (confirmed on OPPO Android 14 / Mali-G76).
// Scalar decode is ~2-3x slower but runs once — pixels are cached to disk after.
#define STBI_NO_SIMD
#include "../stb_image.h"

#include "render/TextureCache.h"
#include "loaders/AssetCache.h"
#include "foundation/MemoryManager.h"
#include "io/FileSystem.h"
#include <android/log.h>
#include <GLES2/gl2.h>
#include <cstring>

#define TAG "TextureCache"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

// ── GL upload ─────────────────────────────────────────────────────────────────
#include "compat/GLGuard.h"

GLuint TextureCache::uploadToGL(const unsigned char* px, int w, int h) {
    // GLGuard validates dimensions, clamps to driver max, checks for GL errors.
    // Returns 0 instead of crashing on broken texture driver.
    return GLGuard::safeUploadTexture(px, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                                      "TextureCache::upload");
}

GLuint TextureCache::uploadToGL(const std::vector<unsigned char>& px, int w, int h) {
    return (!px.empty()) ? uploadToGL(px.data(), w, h) : 0;
}

// ── PNG/JPEG decode via stb_image ─────────────────────────────────────────────
bool TextureCache::decodePNG(const void* data, size_t sz,
                              std::vector<unsigned char>& out, int& w, int& h) {
    // Passing null/zero to stbi_load_from_memory is UB under -O2 -ffast-math:
    // the (NULL < NULL+sz) bounds-check folds to true, stbi reads from address 0,
    // fails to identify the image type, and calls through uninitialised (zero)
    // function pointers in the stbi__jpeg struct -> pc=0 SIGSEGV.
    if (!data || sz == 0) {
        LOGE("decodePNG: null or empty buffer");
        return false;
    }
    int ch = 0;
    unsigned char* px = stbi_load_from_memory(
        (const stbi_uc*)data, (int)sz, &w, &h, &ch, 4);
    if (!px) { LOGE("stbi fail: %s", stbi_failure_reason()); return false; }
    out.assign(px, px + (size_t)(w * h * 4));
    stbi_image_free(px);
    return true;
}

// ── load ──────────────────────────────────────────────────────────────────────
TextureEntry* TextureCache::load(const char* path, AAssetManager* mgr) {
    if (!path || !path[0]) return nullptr;

    // ── 1. In-session RAM hit ─────────────────────────────────────────────────
    auto it = cache.find(path);
    if (it != cache.end()) {
        it->second.refCount++;
        return &it->second;
    }

    TextureEntry& e = cache[path];
    e.path = path;

    // ── 2. Disk cache hit ─────────────────────────────────────────────────────
    if (AssetCache_hasImage(path)) {
        CachedImage img;
        if (AssetCache_loadImage(path, &img)) {
            e.width    = (int)img.width;
            e.height   = (int)img.height;
            e.byteSize = img.dataBytes;

            // Upload to GL FIRST (while pixels are still valid),
            // then optionally keep a RAM copy, then free the load buffer.
            // The old order (assign → free → upload) passed nullptr to
            // glTexImage2D when keepPixels=false → blank grey texture.
            e.id = uploadToGL(
                (const unsigned char*)img.pixels, e.width, e.height);

            if (e.keepPixels) {
                e.pixels.assign(
                    (unsigned char*)img.pixels,
                    (unsigned char*)img.pixels + img.dataBytes);
            }
            MM_FREE(img.pixels);   // safe: already uploaded above

            e.refCount = 1;
            if (e.id) {
                LOGI("DISK HIT '%s' [%dx%d]", path, e.width, e.height);
                return &e;
            }
            e.pixels.clear();
            // Fall through to APK decode
        }
    }

    // ── 3. APK decode + disk save (first launch only) ─────────────────────────
    if (!mgr) {
        LOGE("AAssetManager null for '%s'", path);
        cache.erase(path);
        return nullptr;
    }

    // IMPORTANT: Use AASSET_MODE_STREAMING, never AASSET_MODE_BUFFER.
    // AASSET_MODE_BUFFER triggers AAsset_getBuffer() internally on some code
    // paths and on VPhoneGaga / VMOS the AAsset struct has a zeroed function-
    // pointer table — calling any buffer-related method hard-crashes (SIGSEGV
    // pc=0) instead of returning NULL.  STREAMING mode avoids that path and
    // AAsset_read() works correctly on all devices.
    AAsset* asset = FileSystem::openAsset(path);
    if (!asset) {
        LOGE("Asset not found: %s", path);
        cache.erase(path);
        return nullptr;
    }

    size_t sz = (size_t)AAsset_getLength(asset);
    if (sz == 0) {
        LOGE("Asset is empty: %s", path);
        AAsset_close(asset);
        cache.erase(path);
        return nullptr;
    }

    // Always use AAsset_read() — never AAsset_getBuffer().
    // AAsset_getBuffer() hard-crashes on VPhoneGaga (SIGSEGV pc=0) because the
    // AAsset object returned by the broken driver has a null function-pointer
    // table.  The null-check 'if (!buf)' is never reached because the crash
    // happens inside the call itself.  AAsset_read() is safe on all devices.
    std::vector<unsigned char> readBuf(sz);
    int got = AAsset_read(asset, readBuf.data(), sz);
    AAsset_close(asset);

    if (got != (int)sz) {
        LOGE("AAsset_read short-read '%s' (%d/%zu)", path, got, sz);
        cache.erase(path);
        return nullptr;
    }

    LOGI("AAsset_read OK '%s' (%zu bytes)", path, sz);

    if (!decodePNG(readBuf.data(), sz, e.pixels, e.width, e.height)) {
        cache.erase(path);
        return nullptr;
    }

    e.byteSize = e.pixels.size();
    e.id       = uploadToGL(e.pixels, e.width, e.height);
    e.refCount = 1;

    // Save decoded pixels — use bare path as key (matches future lookups)
    AssetCache_saveImage(path,
                         (uint32_t)e.width, (uint32_t)e.height,
                         GL_RGBA,
                         e.pixels.data(), (uint32_t)e.pixels.size());

    if (!e.keepPixels) e.pixels.clear();

    return e.id ? &e : nullptr;
}

// ── registerExternal ──────────────────────────────────────────────────────────
// Register a texture that was uploaded directly to GL (e.g. from the GLTF
// loader) so that reuploadAll() can restore it after a GL context loss.
// diskKey must match the key passed to AssetCache_saveImage when the pixels
// were saved, so reuploadAll() can reload them from the .img disk cache.
TextureEntry* TextureCache::registerExternal(const char* diskKey, GLuint id,
                                             int w, int h) {
    if (!diskKey || !diskKey[0] || !id) return nullptr;
    auto it = cache.find(diskKey);
    if (it != cache.end()) {
        // Already registered (same session dedup) — just return it.
        return &it->second;
    }
    TextureEntry& e = cache[diskKey];
    e.path     = diskKey;
    e.id       = id;
    e.width    = w;
    e.height   = h;
    e.byteSize = (size_t)(w * h * 4);
    e.refCount = 1;
    // keepPixels=false: pixels come from the disk cache on restore, not RAM.
    e.keepPixels = false;
    e.pixels.clear();
    return &e;
}

TextureEntry* TextureCache::get(const char* path) {
    auto it = cache.find(path);
    return it != cache.end() ? &it->second : nullptr;
}

TextureEntry* TextureCache::getById(GLuint id) {
    for (auto& [k, v] : cache) if (v.id == id) return &v;
    return nullptr;
}

void TextureCache::release(const char* path) {
    auto it = cache.find(path);
    if (it != cache.end()) it->second.refCount--;
}


void TextureCache::reuploadAll() {
    LOGI("Re-uploading %d textures after context restore", (int)cache.size());
    // BUG FIX: do NOT call glDeleteTextures(e.id) here. e.id is a handle from
    // the PREVIOUS EGL context, which has already been torn down (that's why
    // reuploadAll() is being called). Deleting it in the new context is
    // undefined behaviour — depending on the driver it's a harmless no-op, a
    // logged GL error, or (worst case) it deletes a texture that the new
    // context has already allocated with the same reused integer name, e.g.
    // a texture uploaded moments earlier in this same reinit pass by
    // Batch::init()/FONTS.reloadAllTextures(). That is how a nearby object
    // can silently lose its texture/geometry right after a context-recreating
    // resume. Same bug class as ProgramCache_reloadAfterContextLoss() and the
    // old Batch::init(); the correct pattern (already used by
    // Font::reloadTexture()) is to just forget the stale handle.
    for (auto& [path, e] : cache) {
        e.id = 0;

        if (!e.pixels.empty()) {
            e.id = uploadToGL(e.pixels, e.width, e.height);
        } else {
            // keepPixels=false: reload from disk cache
            CachedImage img;
            if (AssetCache_loadImage(path.c_str(), &img)) {
                e.id = uploadToGL((const unsigned char*)img.pixels, e.width, e.height);
                MM_FREE(img.pixels);
            } else {
                LOGE("Re-upload failed '%s' — no pixel data", path.c_str());
            }
        }
    }
}

void TextureCache::destroyAll() {
    for (auto& [path, e] : cache)
        if (e.id) glDeleteTextures(1, &e.id);
    cache.clear();
}

size_t TextureCache::totalMemoryBytes() const {
    size_t total = 0;
    for (auto& [k, v] : cache)
        total += (size_t)(v.width * v.height * 4);
    return total;
}
