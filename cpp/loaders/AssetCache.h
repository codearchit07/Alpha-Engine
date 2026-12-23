#pragma once
// =============================================================================
// engine/AssetCache.h  —  Binary image & 3-D mesh GPU-loadable cache
// =============================================================================
// On first load each asset is decoded/parsed as normal.  The decoded GPU-ready
// data is then serialised to a compact binary file in app-private storage.
// On subsequent runs we read that binary directly — no JSON parsing (GLTF),
// no PNG decode, no vertex wrangling — giving 5-20× faster load times.
//
// Image cache path:
//   <base>/files/Image/<FNV64(srcPath)>.img
//   Binary format: ImgFileHeader + raw pixel bytes (RGBA8, RGB8, …)
//
// Mesh cache path:
//   <base>/files/Models/<FNV64(srcPath)>.mdl
//   Binary format: MdlFileHeader + GPUVert[] + optional SkinVert[]
//                  + MeshPart[] + MatRecord[]
//
// Versioning: if kImgVersion or kMdlVersion is bumped, stale files are
// automatically deleted and recreated on the next load.
//
// Thread safety: NOT thread-safe. Call from a single loading thread.
// =============================================================================

#include <stdint.h>
#include <stddef.h>
#include <GLES2/gl2.h>

// =============================================================================
// Image cache types
// =============================================================================
struct CachedImage {
    uint32_t width;
    uint32_t height;
    GLenum   glFormat;     // GL_RGBA, GL_RGB, GL_LUMINANCE_ALPHA, …
    uint32_t dataBytes;
    void*    pixels;       // malloc'd; caller must free() after GL upload
};

// =============================================================================
// Mesh cache types  (layout matches GPUVert in render/RenderAPI.h — keep in sync)
// =============================================================================
struct CachedVert {
    float x, y, z;          // world-space position
    float nx, ny, nz;       // surface normal
    float u, v;             // texture coordinates
};

struct CachedSkinVert {
    uint16_t joints[4];     // bone indices (matched to skeleton joint list)
    float    weights[4];    // blend weights, sum ≈ 1.0
};

struct CachedMeshPart {
    int start;              // first vertex index in the vertex buffer
    int count;              // number of vertices in this draw call
    int matIndex;           // index into mats[] array
};

struct CachedMat {
    char   texFile[128];    // texture asset path (relative to assets root)
    GLuint texId;           // 0 = use white fallback
};

struct CachedMesh {
    int            vertCount;
    int            partCount;
    int            matCount;
    int            skinVertCount;   // 0 = no skeletal skinning
    CachedVert*    verts;           // [vertCount]
    CachedSkinVert* skinVerts;      // [skinVertCount], nullptr if no skinning
    CachedMeshPart* parts;          // [partCount]
    CachedMat*      mats;           // [matCount]
    // All four pointers are malloc'd; call AssetCache_freeMesh() to release.
};

// =============================================================================
// Lifecycle
// =============================================================================
// basePath: app external-files root, e.g.
//   "/storage/emulated/0/Android/data/com.alpha.naty"
void AssetCache_init(const char* basePath);
void AssetCache_destroy();

// =============================================================================
// Image API
// =============================================================================
// Returns true if a valid, non-stale cache file exists for srcPath.
bool AssetCache_hasImage(const char* srcPath);

// Load pixel data from disk cache.  Returns true + fills *out on success.
// Caller must free(out->pixels) after uploading to OpenGL.
bool AssetCache_loadImage(const char* srcPath, CachedImage* out);

// Serialise decoded pixel data to the disk cache.
// Call this after a successful PNG/JPEG/KTX decode.
bool AssetCache_saveImage(const char* srcPath,
                          uint32_t w, uint32_t h,
                          GLenum glFormat,
                          const void* pixels, uint32_t byteCount);

// =============================================================================
// Mesh API
// =============================================================================
bool AssetCache_hasMesh(const char* srcPath);

// Load GPU-ready vertex data from disk cache.  Returns true + fills *out.
// Call AssetCache_freeMesh() when done with the data.
bool AssetCache_loadMesh(const char* srcPath, CachedMesh* out);

// Serialise vertex data to the disk cache.
// Call after OBJ/GLTF parsing and skinning-data extraction.
bool AssetCache_saveMesh(const char* srcPath, const CachedMesh* mesh);

// Delete the cached .mdl for srcPath so the next launch does a full re-parse.
// Use when the cache is suspected stale (e.g. texture keys changed scheme).
void AssetCache_deleteMesh(const char* srcPath);

// Release all heap memory inside a CachedMesh (does NOT free the struct itself).
void AssetCache_freeMesh(CachedMesh* mesh);

// =============================================================================
// Diagnostics
// =============================================================================
void AssetCache_logStats();
