// =============================================================================
// loaders/GltfLoader.h  —  GLTF 2.0 / GLB loader for TDWorld  (uses tinygltf)
// =============================================================================
// Drop-in replacement for the hand-rolled JSON parser version.
//
// WHY tinygltf?
//   The old loader had a hard-coded accessor limit (_GNACC = 512).
//   Walking.gltf has 404 accessors.  Any GLTF with more would silently drop
//   animation channels -> chicken-bones on all limbs.
//   tinygltf has NO such hard limits; it reads every accessor, node, skin,
//   and animation channel the file contains.
//
// SETUP (one time, per project):
//   1. Download tiny_gltf.h from  https://github.com/syoyo/tinygltf
//      (single-file library, header-only)
//   2. Place tiny_gltf.h next to this file  (or anywhere on your include path)
//   3. In exactly ONE .cpp that includes this file (render/*.cpp in TDWorld),
//      define the implementation macros BEFORE the #include:
//
//        #define TINYGLTF_IMPLEMENTATION
//        #define STB_IMAGE_IMPLEMENTATION        // only if not already defined
//        #define STB_IMAGE_WRITE_IMPLEMENTATION  // only if not already defined
//        #include "gltf_loader.h"
//
//      All other .cpp files that only need loadGLTFIntoMesh() just include
//      loaders/GltfLoader.h normally (no defines needed).
//
// Android NDK note:
//   tinygltf uses std::string, std::vector, and <fstream>.
//   This loader installs AAssetManager callbacks so all I/O goes through
//   the APK asset system -- no filesystem permissions needed.
//
// render/*.cpp integration change:
//   Replace the old block:
//       #define STB_IMAGE_IMPLEMENTATION
//       #include "gltf_loader.h"
//   with:
//       #define TINYGLTF_IMPLEMENTATION
//       #define STB_IMAGE_IMPLEMENTATION
//       #define STB_IMAGE_WRITE_IMPLEMENTATION
//       #include "gltf_loader.h"
//
//   Everything else in render/*.cpp (API_loadGLTFMesh, API_setGLTFBaseDir,
//   API_resolveGLTFUri) stays unchanged.
// =============================================================================
#pragma once
#include "foundation/Profiler.h"
#include "foundation/EngineSettings.h"
#include "render/TexCompress.h"
void API_markTextureOpaque(unsigned tex);   // render/RenderGlobals.cpp: the texture has no alpha channel
#include <cstring>

// ── tinygltf single-header library ───────────────────────────────────────────
// Implementation macros are defined by the including translation unit (render/*.cpp).
// The guards below are set here as documentation / safety; render/*.cpp sets them
// before this header is included, so these are effectively no-ops in practice.
#ifndef TINYGLTF_NO_STB_IMAGE_WRITE
#  define TINYGLTF_NO_STB_IMAGE_WRITE        // we never write images
#endif
#ifndef TINYGLTF_NO_INCLUDE_STB_IMAGE_WRITE
#  define TINYGLTF_NO_INCLUDE_STB_IMAGE_WRITE
#endif
#include "tiny_gltf.h"   // download: github.com/syoyo/tinygltf

// Engine types already in scope when render/*.cpp includes this file:
//   GPUVert, Mesh, MatSlot, MeshPart, MAX_*, gMeshes, gMeshCount -- from render/RenderAPI.h
//   Anim3D::* -- from Animation3D.h
//   TDWorld::ColTri -- from world/Collider.h
//   gAPIMgr, stgVert, stgVertN, STAGE_FACES -- from render/*.cpp

// ── Symbols from render/*.cpp ──────────────────────────────────────────────────────
// loaders/GltfLoader.h is #include'd directly inside render/*.cpp, so it shares the same
// translation unit.  Non-static globals need extern; statics are visible directly.
extern AAssetManager* gAPIMgr;       // non-static global in render/*.cpp
extern Mesh           gMeshes[MAX_MESHES]; // non-static global in render/*.cpp
extern int            gMeshCount;    // non-static global in render/*.cpp
extern char           g_gltfBaseDir[256];  // non-static global in render/*.cpp
// AssetCache — disk pixel cache for GLTF images (included via render/*.cpp's TU)
#include "loaders/AssetCache.h"
#include "foundation/MemoryManager.h"
#include "io/FileSystem.h"
#include <vector>
#include <cctype>
#include <functional>
#include <algorithm>
// stgVert / stgVertN / STAGE_FACES: static in render/*.cpp — visible here because
// this file is included inside that same translation unit.  NO extern needed.
// (extern on a static = undefined behaviour / wrong symbol = null-ptr writes)
#ifndef STAGE_FACES
#  define STAGE_FACES 262144
#endif

// =============================================================================
// Android AAssetManager filesystem callbacks for tinygltf
// =============================================================================
// tinygltf's default back-end uses std::fstream which does not work for APK
// assets.  We redirect every file operation through AAssetManager.

static bool _tg_FileExists(const std::string& path, void* /*user*/) {
    AAsset* a = FileSystem::openAsset(path.c_str());
    if (a) { AAsset_close(a); return true; }
    // Retry with base-dir prefix for bare filenames like "Walking.bin"
    if (g_gltfBaseDir[0] != '\0' && path.find('/') == std::string::npos) {
        std::string full = std::string(g_gltfBaseDir) + path;
        a = FileSystem::openAsset(full.c_str());
        if (a) { AAsset_close(a); return true; }
    }
    return false;
}

static std::string _tg_ExpandFilePath(const std::string& path,
                                       void* /*user*/) {
    return path;  // paths are already relative to assets root
}

static bool _tg_ReadWholeFile(std::vector<unsigned char>* out,
                               std::string* /*err*/,
                               const std::string& filepath,
                               void* /*user*/) {
    // Try the path as-is first (handles absolute paths and already-prefixed paths)
    AAsset* a = FileSystem::openAsset(filepath.c_str());
    // If not found and path is relative, try prepending g_gltfBaseDir.
    // This lets tinygltf resolve "Walking.bin" -> "Animation/Walking.bin"
    // without needing a base_dir argument on LoadASCIIFromFile.
    if (!a && g_gltfBaseDir[0] != '\0' && filepath.find('/') == std::string::npos) {
        std::string full = std::string(g_gltfBaseDir) + filepath;
        a = FileSystem::openAsset(full.c_str());
    }
    if (!a) return false;
    size_t sz = (size_t)AAsset_getLength(a);
    out->resize(sz);
    AAsset_read(a, out->data(), sz);  // never AAsset_getBuffer — crashes on VPhoneGaga
    AAsset_close(a);
    return true;
}

static bool _tg_WriteWholeFile(std::string* /*err*/,
                                const std::string& /*path*/,
                                const std::vector<unsigned char>& /*data*/,
                                void* /*user*/) {
    return false;  // writing is never needed
}

// =============================================================================
// Internal helpers
// =============================================================================

// Create a 1x1 solid-colour GL_RGBA texture (fallback when no image exists).
// Colors are stored as sRGB bytes — the shader's pow(2.2) decode will linearize
// them correctly just like any other texture.
static GLuint _makeSolidTex(float r, float g, float b) {
    // Clamp
    auto clamp01 = [](float v){ return v<0.f?0.f:v>1.f?1.f:v; };
    r=clamp01(r); g=clamp01(g); b=clamp01(b);
    unsigned char px[4] = {
        (unsigned char)(r * 255.f),
        (unsigned char)(g * 255.f),
        (unsigned char)(b * 255.f),
        255u
    };
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

// Encode a solid color as a special texFile key: "solid:RRGGBB"
// so the cache-hit path can recreate the 1×1 texture without an .img file.
static void _solidTexKey(float r, float g, float b, char* out, int sz) {
    int ir=(int)(r*255.f+0.5f), ig=(int)(g*255.f+0.5f), ib=(int)(b*255.f+0.5f);
    snprintf(out, sz, "solid:%02X%02X%02X", ir, ig, ib);
}
static GLuint _solidTexFromKey(const char* key) {
    // key format: "solid:RRGGBB"
    if (!key || strncmp(key,"solid:",6)!=0) return 0;
    int r=0,g=0,b=0;
    sscanf(key+6, "%02X%02X%02X", &r, &g, &b);
    return _makeSolidTex(r/255.f, g/255.f, b/255.f);
}

// Opaque model textures are uploaded as ETC2 RGB8 (render/TexCompress.h): 1/8 of the memory traffic of RGBA8 for every texel the shader
// samples. The compressed chain (all mip levels) is encoded ONCE and kept in the asset cache under "<key>#etc2", so later launches only read
// it. Returns 0 (the caller uploads RGBA8 as before) for: the setting off, an OpenGL ES 2 context, tiny textures, a texture with an alpha
// channel (cut-outs keep their alpha), or any GL error while uploading.
static bool _etc2Supported() {
    static int s = -1;
    if (s < 0) {
        const char* v = (const char*)glGetString(GL_VERSION);
        s = (v && strstr(v, "OpenGL ES 3")) ? 1 : 0;       // ETC2 is part of core OpenGL ES 3.0
    }
    return s == 1;
}

static GLuint _uploadCompressed(const unsigned char* px, int w, int h, const char* cacheKey) {
    if (!gSettings.render.compressedTextures || !cacheKey || !cacheKey[0] || w < 16 || h < 16 || !_etc2Supported()) return 0;

    char key[160];
    snprintf(key, sizeof key, "%s#etc2", cacheKey);
    size_t expect = 0;
    const int levels = TexCompress::levelCount(w, h);
    for (int l = 0; l < levels; l++) expect += TexCompress::levelBytes(w >> l > 0 ? w >> l : 1, h >> l > 0 ? h >> l : 1);

    std::vector<uint8_t> built;
    CachedImage img;
    img.pixels = nullptr;
    const uint8_t* data = nullptr;
    bool fromCache = false;
    if (AssetCache_loadImage(key, &img)) {
        if (img.glFormat == TexCompress::kGlCompressedRgb8Etc2 && (int)img.width == w && (int)img.height == h && img.dataBytes == expect) {
            data = (const uint8_t*)img.pixels;
            fromCache = true;
        } else {
            MM_FREE(img.pixels);
            img.pixels = nullptr;
        }
    }
    if (!data) {
        if (!px || !TexCompress::isOpaque(px, w, h)) return 0;
        TexCompress::compressMipChain(px, w, h, built, 4);
        if (built.size() != expect) return 0;
        data = built.data();
        AssetCache_saveImage(key, (uint32_t)w, (uint32_t)h, TexCompress::kGlCompressedRgb8Etc2, data, (uint32_t)expect);
    }

    while (glGetError() != GL_NO_ERROR) {}                  // start from a clean error state
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    size_t offset = 0;
    for (int l = 0; l < levels; l++) {
        const int lw = w >> l > 0 ? w >> l : 1, lh = h >> l > 0 ? h >> l : 1;
        const size_t sz = TexCompress::levelBytes(lw, lh);
        glCompressedTexImage2D(GL_TEXTURE_2D, l, TexCompress::kGlCompressedRgb8Etc2, lw, lh, 0, (GLsizei)sz, data + offset);
        offset += sz;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    const bool ok = glGetError() == GL_NO_ERROR;
    glBindTexture(GL_TEXTURE_2D, 0);
    if (fromCache) MM_FREE(img.pixels);
    if (!ok) {
        glDeleteTextures(1, &tex);
        return 0;
    }
    Prof::registerTexture(tex, w, h, 0.5f, true);           // profiler: 4 bits per texel (+ the mip chain)
    API_markTextureOpaque(tex);                             // ETC2 RGB8 has no alpha: the static-chunk shader may skip the alpha test for it
    TEXTURES.registerExternal(cacheKey, tex, w, h);
    return tex;
}

// Upload a decoded RGBA pixel buffer as a mipmapped GL texture.
// cacheKey: if non-null, pixel data is also written to AssetCache AND the
//           texture is registered in TextureCache so reuploadAll() can restore
//           it after a GL context loss.
static GLuint _uploadTex(const unsigned char* px, int w, int h,
                          const char* cacheKey = nullptr) {
    // Save to disk cache (first launch only — saveImage skips if already present)
    if (cacheKey && cacheKey[0] && px && w > 0 && h > 0 && !AssetCache_hasImage(cacheKey)) {     // (the cache hit path used to rewrite every .img on every launch)
        AssetCache_saveImage(cacheKey,
                             (uint32_t)w, (uint32_t)h,
                             GL_RGBA,
                             px, (uint32_t)(w * h * 4));
    }
    if (GLuint packed = _uploadCompressed(px, w, h, cacheKey)) return packed;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    Prof::registerTexture(tex, w, h, 4, true);      // profiler: model textures (with their mip chain)
    // Register with TextureCache so reuploadAll() restores it after context loss.
    // diskKey = cacheKey, pixels come from AssetCache on restore.
    if (cacheKey && cacheKey[0] && tex)
        TEXTURES.registerExternal(cacheKey, tex, w, h);
    return tex;
}

// Try to load a GLTF image from the disk cache before falling back to
// the tinygltf-decoded buffer.  Returns 0 if no cache entry exists.
// Either way, the returned texture is registered in TextureCache via _uploadTex.
// Largest texture edge kept for glTF images. A character with three 4096x4096
// textures costs ~270 MB of GPU memory (+ 64 MB per disk-cache file) and is
// what makes a phone run out of memory; 2048 is plenty at this screen size.
static int g_gltfMaxTexSize = 1024;   // set from engine_config.toml render.maxTextureSize before each load (texture LOD: bigger images are halved)

static GLuint _uploadTexCached(const char* cacheKey,
                                const unsigned char* px, int w, int h) {
    // FIX: this used to load the pixels back from the disk cache when the key
    // existed. The key is only "<file>_<image name>", so after you REPLACE a
    // model that reuses an image name (file9.png ...) the OLD image was
    // resurrected instead of the new one. tinygltf has already decoded the
    // PNG into `px` at this point anyway, so always upload those pixels and
    // just (re)write the cache entry (needed for GL-context-loss restore).
    std::vector<unsigned char> bufA, bufB;
    const unsigned char* src = px;
    int sw = w, sh = h;
    while (src && (sw > g_gltfMaxTexSize || sh > g_gltfMaxTexSize)) {
        int nw = sw > 1 ? sw / 2 : 1, nh = sh > 1 ? sh / 2 : 1;
        std::vector<unsigned char>& dst = (src == bufA.data()) ? bufB : bufA;
        dst.assign((size_t)nw * nh * 4, 0);
        for (int y = 0; y < nh; y++) {
            for (int x = 0; x < nw; x++) {
                int x0 = x * 2, y0 = y * 2;
                int x1 = x0 + 1 < sw ? x0 + 1 : x0, y1 = y0 + 1 < sh ? y0 + 1 : y0;
                for (int c = 0; c < 4; c++) {
                    int sum = src[((size_t)y0*sw + x0)*4 + c] + src[((size_t)y0*sw + x1)*4 + c]
                            + src[((size_t)y1*sw + x0)*4 + c] + src[((size_t)y1*sw + x1)*4 + c];
                    dst[((size_t)y*nw + x)*4 + c] = (unsigned char)((sum + 2) / 4);
                }
            }
        }
        src = dst.data(); sw = nw; sh = nh;
    }
    return _uploadTex(src, sw, sh, cacheKey);
}

// ── glTF node transforms (column-major 4x4) ─────────────────────────────────
static void _gMat4Identity(float* m) { for (int i = 0; i < 16; i++) m[i] = (i % 5 == 0) ? 1.f : 0.f; }
static void _gMat4Mul(const float* a, const float* b, float* out) {   // out = a * b
    float t[16];
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            float v = 0.f;
            for (int k = 0; k < 4; k++) v += a[k*4 + r] * b[c*4 + k];
            t[c*4 + r] = v;
        }
    for (int i = 0; i < 16; i++) out[i] = t[i];
}
// Rest translation / rotation(quat xyzw) / scale of a node, from TRS or from a matrix.
static void _gNodeRestTRS(const tinygltf::Node& n, float* t, float* q, float* sc) {
    t[0]=t[1]=t[2]=0; q[0]=q[1]=q[2]=0; q[3]=1; sc[0]=sc[1]=sc[2]=1;
    if (n.matrix.size() == 16) {
        float m[16]; for (int i = 0; i < 16; i++) m[i] = (float)n.matrix[i];
        t[0]=m[12]; t[1]=m[13]; t[2]=m[14];
        float sx = sqrtf(m[0]*m[0]+m[1]*m[1]+m[2]*m[2]);
        float sy = sqrtf(m[4]*m[4]+m[5]*m[5]+m[6]*m[6]);
        float sz = sqrtf(m[8]*m[8]+m[9]*m[9]+m[10]*m[10]);
        sc[0]=sx; sc[1]=sy; sc[2]=sz;
        if (sx < 1e-8f) sx = 1.f; if (sy < 1e-8f) sy = 1.f; if (sz < 1e-8f) sz = 1.f;
        float r00=m[0]/sx, r10=m[1]/sx, r20=m[2]/sx;
        float r01=m[4]/sy, r11=m[5]/sy, r21=m[6]/sy;
        float r02=m[8]/sz, r12=m[9]/sz, r22=m[10]/sz;
        float tr = r00 + r11 + r22;
        if (tr > 0.f) { float S = sqrtf(tr + 1.f) * 2.f; q[3]=0.25f*S; q[0]=(r21-r12)/S; q[1]=(r02-r20)/S; q[2]=(r10-r01)/S; }
        else if (r00 > r11 && r00 > r22) { float S = sqrtf(1.f + r00 - r11 - r22) * 2.f; q[3]=(r21-r12)/S; q[0]=0.25f*S; q[1]=(r01+r10)/S; q[2]=(r02+r20)/S; }
        else if (r11 > r22) { float S = sqrtf(1.f + r11 - r00 - r22) * 2.f; q[3]=(r02-r20)/S; q[0]=(r01+r10)/S; q[1]=0.25f*S; q[2]=(r12+r21)/S; }
        else { float S = sqrtf(1.f + r22 - r00 - r11) * 2.f; q[3]=(r10-r01)/S; q[0]=(r02+r20)/S; q[1]=(r12+r21)/S; q[2]=0.25f*S; }
        return;
    }
    if (n.translation.size()==3) { t[0]=(float)n.translation[0]; t[1]=(float)n.translation[1]; t[2]=(float)n.translation[2]; }
    if (n.rotation.size()==4)    { q[0]=(float)n.rotation[0]; q[1]=(float)n.rotation[1]; q[2]=(float)n.rotation[2]; q[3]=(float)n.rotation[3]; }
    if (n.scale.size()==3)       { sc[0]=(float)n.scale[0]; sc[1]=(float)n.scale[1]; sc[2]=(float)n.scale[2]; }
}

// ── small quaternion helpers for animation retargeting (xyzw) ────────────────
struct GQ { float x, y, z, w; };
static inline GQ _qmul(GQ a, GQ b) {
    return { a.w*b.x + a.x*b.w + a.y*b.z - a.z*b.y,
             a.w*b.y - a.x*b.z + a.y*b.w + a.z*b.x,
             a.w*b.z + a.x*b.y - a.y*b.x + a.z*b.w,
             a.w*b.w - a.x*b.x - a.y*b.y - a.z*b.z };
}
static inline GQ _qconj(GQ a) { return { -a.x, -a.y, -a.z, a.w }; }
static inline GQ _qnorm(GQ a) {
    float l = sqrtf(a.x*a.x + a.y*a.y + a.z*a.z + a.w*a.w);
    return l > 1e-8f ? GQ{ a.x/l, a.y/l, a.z/l, a.w/l } : GQ{ 0, 0, 0, 1 };
}
static inline void _qrot(GQ q, const float* v, float* o) {           // o = q * v * q^-1
    GQ p = { v[0], v[1], v[2], 0.f };
    GQ r = _qmul(_qmul(q, p), _qconj(q));
    o[0] = r.x; o[1] = r.y; o[2] = r.z;
}
// Rotation part of a column-major 4x4 (scale removed) as a quaternion.
static GQ _gMatToQuat(const float* m) {
    float sx = sqrtf(m[0]*m[0]+m[1]*m[1]+m[2]*m[2]); if (sx < 1e-8f) sx = 1.f;
    float sy = sqrtf(m[4]*m[4]+m[5]*m[5]+m[6]*m[6]); if (sy < 1e-8f) sy = 1.f;
    float sz = sqrtf(m[8]*m[8]+m[9]*m[9]+m[10]*m[10]); if (sz < 1e-8f) sz = 1.f;
    float r00=m[0]/sx, r10=m[1]/sx, r20=m[2]/sx, r01=m[4]/sy, r11=m[5]/sy, r21=m[6]/sy, r02=m[8]/sz, r12=m[9]/sz, r22=m[10]/sz;
    float tr = r00 + r11 + r22; GQ q;
    if (tr > 0.f) { float S = sqrtf(tr + 1.f) * 2.f; q = { (r21-r12)/S, (r02-r20)/S, (r10-r01)/S, 0.25f*S }; }
    else if (r00 > r11 && r00 > r22) { float S = sqrtf(1.f + r00 - r11 - r22) * 2.f; q = { 0.25f*S, (r01+r10)/S, (r02+r20)/S, (r21-r12)/S }; }
    else if (r11 > r22) { float S = sqrtf(1.f + r11 - r00 - r22) * 2.f; q = { (r01+r10)/S, 0.25f*S, (r12+r21)/S, (r02-r20)/S }; }
    else { float S = sqrtf(1.f + r22 - r00 - r11) * 2.f; q = { (r02+r20)/S, (r12+r21)/S, 0.25f*S, (r10-r01)/S }; }
    return _qnorm(q);
}

static void _gNodeLocal(const tinygltf::Node& n, float* out) {
    if (n.matrix.size() == 16) { for (int i = 0; i < 16; i++) out[i] = (float)n.matrix[i]; return; }
    float tx=0,ty=0,tz=0, qx=0,qy=0,qz=0,qw=1, sx=1,sy=1,sz=1;
    if (n.translation.size()==3) { tx=(float)n.translation[0]; ty=(float)n.translation[1]; tz=(float)n.translation[2]; }
    if (n.rotation.size()==4)    { qx=(float)n.rotation[0]; qy=(float)n.rotation[1]; qz=(float)n.rotation[2]; qw=(float)n.rotation[3]; }
    if (n.scale.size()==3)       { sx=(float)n.scale[0]; sy=(float)n.scale[1]; sz=(float)n.scale[2]; }
    float xx=qx*qx, yy=qy*qy, zz=qz*qz, xy=qx*qy, xz=qx*qz, yz=qy*qz, wx=qw*qx, wy=qw*qy, wz=qw*qz;
    out[0]=(1-2*(yy+zz))*sx; out[1]=(2*(xy+wz))*sx;   out[2]=(2*(xz-wy))*sx;   out[3]=0;
    out[4]=(2*(xy-wz))*sy;   out[5]=(1-2*(xx+zz))*sy; out[6]=(2*(yz+wx))*sy;   out[7]=0;
    out[8]=(2*(xz+wy))*sz;   out[9]=(2*(yz-wx))*sz;   out[10]=(1-2*(xx+yy))*sz;out[11]=0;
    out[12]=tx; out[13]=ty; out[14]=tz; out[15]=1;
}
static void _gNodeWorld(const tinygltf::Model& mdl, const std::vector<int>& parent, int ni, float* out) {
    int chain[64]; int n = 0;
    for (int c = ni; c >= 0 && n < 64; c = parent[c]) chain[n++] = c;
    _gMat4Identity(out);
    for (int i = n - 1; i >= 0; i--) {                 // root first
        float loc[16]; _gNodeLocal(mdl.nodes[chain[i]], loc);
        _gMat4Mul(out, loc, out);
    }
}

// Read one float component from a typed accessor element.
// component: 0..numComponents-1 within that element.
static float _accF(const tinygltf::Model& mdl, int accIdx,
                    int elemIdx, int component)
{
    if (accIdx < 0 || accIdx >= (int)mdl.accessors.size()) return 0.f;
    const tinygltf::Accessor&   acc = mdl.accessors   [accIdx];
    const tinygltf::BufferView& bv  = mdl.bufferViews [acc.bufferView];
    const unsigned char*        base=
        mdl.buffers[bv.buffer].data.data() + bv.byteOffset + acc.byteOffset;

    int compSz  = tinygltf::GetComponentSizeInBytes(acc.componentType);
    int numComp = tinygltf::GetNumComponentsInType (acc.type);
    int stride  = (bv.byteStride > 0) ? (int)bv.byteStride : (compSz * numComp);

    const unsigned char* ptr = base + (size_t)elemIdx * stride
                                     + (size_t)component * compSz;

    switch (acc.componentType) {
        case TINYGLTF_COMPONENT_TYPE_FLOAT: {
            float v; memcpy(&v, ptr, 4); return v; }
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:  return *ptr / 255.f;
        case TINYGLTF_COMPONENT_TYPE_BYTE:           return ((int8_t)*ptr)/127.f;
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
            uint16_t s; memcpy(&s, ptr, 2); return s / 65535.f; }
        default: return 0.f;
    }
}

// Read one unsigned-integer component (for index buffers and JOINTS_0).
static uint32_t _accU(const tinygltf::Model& mdl, int accIdx, int elemIdx)
{
    if (accIdx < 0 || accIdx >= (int)mdl.accessors.size()) return 0;
    const tinygltf::Accessor&   acc = mdl.accessors   [accIdx];
    const tinygltf::BufferView& bv  = mdl.bufferViews [acc.bufferView];
    const unsigned char*        ptr =
        mdl.buffers[bv.buffer].data.data() + bv.byteOffset + acc.byteOffset
        + (size_t)elemIdx * tinygltf::GetComponentSizeInBytes(acc.componentType);

    switch (acc.componentType) {
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:  return *ptr;
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
            uint16_t s; memcpy(&s, ptr, 2); return s; }
        case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
            uint32_t u; memcpy(&u, ptr, 4); return u; }
        default: return 0;
    }
}

// =============================================================================
// loadGLTFIntoMesh  (called by API_loadGLTFMesh in render/*.cpp)
// =============================================================================
static int loadGLTFIntoMesh(const char* file)
{
    if (gMeshCount >= MAX_MESHES) { LOGE("MAX_MESHES"); return -1; }

    // geomFromCache=true when the disk .mdl cache restores geometry/textures/VBO
    // but we still fall through to the full tinygltf parse for skeleton+animations.
    bool geomFromCache = false;

    // ── Fast path: disk-cache hit from a previous launch ─────────────────────
    // If AssetCache_saveMesh() already wrote a .mdl for this GLTF, reload
    // geometry + textures from disk — no tinygltf parse, no PNG decode.
    // Animations are NOT cached in the .mdl; after a cache hit the caller
    // should call API_loadGLTFAnim() to load clips from an animation GLTF.
    // The .mdl geometry cache is DISABLED for glTF (kGltfMeshCache = false):
    //  * its key is only the file path, so replacing a model kept serving the
    //    OLD geometry/materials (this is what produced the broken character);
    //  * a hit still re-parsed the whole glTF for the skeleton and re-decoded
    //    every PNG, so it saved almost nothing.
    static const bool kGltfMeshCache = false;
    if (kGltfMeshCache && AssetCache_hasMesh(file)) {
        CachedMesh cm;
        if (AssetCache_loadMesh(file, &cm)) {
            Mesh* m = &gMeshes[gMeshCount];   // same slot the full parse would use
            memset(m, 0, sizeof(Mesh));
            strncpy(m->file, file, 127);

            m->matCount  = cm.matCount  < MAX_MESH_MATS  ? cm.matCount  : MAX_MESH_MATS;
            m->partCount = cm.partCount < MAX_MESH_PARTS ? cm.partCount : MAX_MESH_PARTS;

            // Re-upload textures from AssetCache disk image (no stb / APK open)
            bool texOK = true;
            for (int i = 0; i < m->matCount; i++) {
                strncpy(m->mats[i].name, cm.mats[i].texFile, 63);
                m->mats[i].name[63] = '\0';
                if (m->mats[i].name[0]) {
                    if (strncmp(m->mats[i].name, "solid:", 6) == 0) {
                        // Solid color material — recreate 1×1 texture from encoded key
                        m->mats[i].tex = _solidTexFromKey(m->mats[i].name);
                    } else {
                        CachedImage img;
                        if (AssetCache_loadImage(m->mats[i].name, &img)) {
                            m->mats[i].tex = _uploadTex(
                                (const unsigned char*)img.pixels,
                                (int)img.width, (int)img.height,
                                m->mats[i].name);
                            MM_FREE(img.pixels);
                        } else {
                            MM_LOGW("GLTF cache: texture key '%s' not found — invalidating .mdl",
                                 m->mats[i].name);
                            AssetCache_deleteMesh(file);
                            texOK = false;
                            break;
                        }
                    }
                }
            }
            if (!texOK) {
                // Mesh entry is incomplete — undo and fall through to full parse
                if (m->vbo) { glDeleteBuffers(1, &m->vbo); m->vbo = 0; }
                MM_FREE(m->cpuVerts); m->cpuVerts = nullptr;
                MM_FREE(m->ctris);    m->ctris    = nullptr;
                AssetCache_freeMesh(&cm);
                geomFromCache = false;
                // Don't return — fall through to full parse below
            } else {
                for (int i = 0; i < m->partCount; i++) {
                    m->parts[i].start = cm.parts[i].start;
                    m->parts[i].count = cm.parts[i].count;
                    m->parts[i].mat   = cm.parts[i].matIndex;
                }
                m->vertCount = cm.vertCount;

                // Collision tris
                m->triCount = cm.vertCount / 3;
                m->ctris    = MM_ALLOC_T(TDWorld::ColTri, m->triCount);
                if (m->ctris) {
                    for (int i = 0; i < m->triCount; i++)
                        m->ctris[i] = {
                            { cm.verts[i*3+0].x, cm.verts[i*3+0].y, cm.verts[i*3+0].z },
                            { cm.verts[i*3+1].x, cm.verts[i*3+1].y, cm.verts[i*3+1].z },
                            { cm.verts[i*3+2].x, cm.verts[i*3+2].y, cm.verts[i*3+2].z }};
                }

                // AABB
                m->aabbMin = m->aabbMax = { cm.verts[0].x, cm.verts[0].y, cm.verts[0].z };
                for (int i = 1; i < cm.vertCount; i++) {
                    if (cm.verts[i].x < m->aabbMin.x) m->aabbMin.x = cm.verts[i].x;
                    if (cm.verts[i].y < m->aabbMin.y) m->aabbMin.y = cm.verts[i].y;
                    if (cm.verts[i].z < m->aabbMin.z) m->aabbMin.z = cm.verts[i].z;
                    if (cm.verts[i].x > m->aabbMax.x) m->aabbMax.x = cm.verts[i].x;
                    if (cm.verts[i].y > m->aabbMax.y) m->aabbMax.y = cm.verts[i].y;
                    if (cm.verts[i].z > m->aabbMax.z) m->aabbMax.z = cm.verts[i].z;
                }

                // CPU verts + static VBO
                m->cpuVerts = MM_ALLOC_T(GPUVert, cm.vertCount);
                if (m->cpuVerts) {
                    for (int i = 0; i < cm.vertCount; i++)
                        m->cpuVerts[i] = { cm.verts[i].x,  cm.verts[i].y,  cm.verts[i].z,
                                           cm.verts[i].nx, cm.verts[i].ny, cm.verts[i].nz,
                                           cm.verts[i].u,  cm.verts[i].v };
                }
                glGenBuffers(1, &m->vbo);
                glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
                glBufferData(GL_ARRAY_BUFFER, cm.vertCount * (int)sizeof(GPUVert),
                             m->cpuVerts, GL_STATIC_DRAW);
                glBindBuffer(GL_ARRAY_BUFFER, 0);

                AssetCache_freeMesh(&cm);
                LOGI("GLTF CACHE HIT '%s': %d verts, %d mats — continuing for skeleton",
                     file, m->vertCount, m->matCount);
                geomFromCache = true;
            }

        }
        // corrupt cache → fall through to full parse
    }

    // ── 1. Parse with tinygltf ────────────────────────────────────────────────
    tinygltf::TinyGLTF loader;
    tinygltf::Model    model;
    std::string        err, warn;

    // Redirect all file I/O through AAssetManager (Android APK assets).
    // Zero-initialize first so any version-specific fields (e.g. GetFileSize
    // added in newer tinygltf) are null rather than garbage.
    tinygltf::FsCallbacks fs = {};
    fs.FileExists     = _tg_FileExists;
    fs.ExpandFilePath = _tg_ExpandFilePath;
    fs.ReadWholeFile  = _tg_ReadWholeFile;
    fs.WriteWholeFile = _tg_WriteWholeFile;
    fs.user_data      = nullptr;
    loader.SetFsCallbacks(fs);

    // Base directory for relative URIs like "Walking.bin"
    // (set by world/*.cpp::loadGLTF via API_setGLTFBaseDir before calling us)
    std::string baseDir(g_gltfBaseDir);

    // Detect GLB by magic bytes
    bool isGLB = false;
    {
        const char* dot = strrchr(file, '.');
        if (dot && !strcasecmp(dot, ".glb")) isGLB = true;
        AAsset* probe = FileSystem::openAsset(file);
        if (probe) {
            uint8_t hdr[4] = {};
            if (AAsset_getLength(probe) >= 4)
                AAsset_read(probe, hdr, 4);  // never AAsset_getBuffer — crashes on VPhoneGaga
            AAsset_close(probe);
            if (hdr[0]==0x67&&hdr[1]==0x6C&&hdr[2]==0x54&&hdr[3]==0x46)
                isGLB = true;
        }
    }

    bool ok = false;

    if (isGLB) {
        std::vector<unsigned char> raw;
        std::string loadErr;
        if (!_tg_ReadWholeFile(&raw, &loadErr, std::string(file), nullptr)) {
            LOGE("GLTF: cannot open '%s'", file);
            return -1;
        }
        // LoadBinaryFromMemory 6-arg form is consistent across tinygltf versions.
        ok = loader.LoadBinaryFromMemory(&model, &err, &warn,
                                          raw.data(), (unsigned int)raw.size(),
                                          baseDir);
    } else {
        // Do NOT use LoadASCIIFromFile: tinygltf's SetFsCallbacks is not
        // guaranteed to override the initial file-read on all versions — some
        // builds fall back to std::fstream which cannot open Android APK assets.
        // Instead, read the .gltf bytes ourselves via AAssetManager (same
        // path that already works for the GLB branch above), then pass the
        // raw content to LoadASCIIFromString.
        // tinygltf still calls our fs callbacks for external buffers
        // (buffer.bin) from inside LoadASCIIFromString, which is fine because
        // those callbacks are installed via SetFsCallbacks and _tg_ReadWholeFile
        // prepends g_gltfBaseDir automatically for bare filenames.
        std::vector<unsigned char> gltfBytes;
        std::string readErr;
        if (!_tg_ReadWholeFile(&gltfBytes, &readErr, std::string(file), nullptr)) {
            LOGE("GLTF: cannot open '%s'", file);
            return -1;
        }
        // baseDir = "Animation/" — tinygltf resolves "buffer.bin" -> "Animation/buffer.bin"
        ok = loader.LoadASCIIFromString(
                &model, &err, &warn,
                reinterpret_cast<const char*>(gltfBytes.data()),
                (unsigned int)gltfBytes.size(),
                baseDir);
    }

    if (!warn.empty()) LOGI("GLTF warn '%s': %s", file, warn.c_str());
    if (!ok) {
        LOGE("GLTF parse FAILED '%s': %s", file, err.c_str());
        return -1;
    }


    // ── 2. Upload textures ────────────────────────────────────────────────────
    // imgKeys[i] = cache key for image i (real image URI-based key)
    // matKeys[i] = cache key for material i (may be imgKeys[src] or "solid:RRGGBB")
    std::vector<std::string> imgKeys(model.images.size());
    std::vector<std::string> matKeys(model.materials.size());
    std::vector<GLuint> imgTex(model.images.size(), 0u);
    std::vector<GLuint> matTex(model.materials.size(), 0u);
    if (!geomFromCache) {
        for (int i = 0; i < (int)model.images.size(); i++) {
            const tinygltf::Image& img = model.images[i];
            const char* fbase = file;
            for (const char* p = file; *p; p++)
                if (*p == '/' || *p == '\\') fbase = p + 1;
            const std::string& uri = img.uri.empty() ? img.name : img.uri;
            char cacheKey[128];
            snprintf(cacheKey, sizeof(cacheKey), "%s_%s", fbase, uri.c_str());
            imgKeys[i] = cacheKey;
            if (!img.image.empty())
                imgTex[i] = _uploadTexCached(cacheKey, img.image.data(),
                                              img.width, img.height);
        }
        for (int i = 0; i < (int)model.materials.size(); i++) {
            const tinygltf::Material& mat = model.materials[i];
            int ti = mat.pbrMetallicRoughness.baseColorTexture.index;
            if (ti >= 0 && ti < (int)model.textures.size()) {
                int src = model.textures[ti].source;
                if (src >= 0 && src < (int)imgTex.size()) {
                    matTex[i]  = imgTex[src];
                    matKeys[i] = imgKeys[src];
                }
            }
            if (!matTex[i]) {
                const auto& cf = mat.pbrMetallicRoughness.baseColorFactor;
                matTex[i] = _makeSolidTex((float)cf[0],(float)cf[1],(float)cf[2]);
                char solidKey[32];
                _solidTexKey((float)cf[0],(float)cf[1],(float)cf[2],
                             solidKey, sizeof(solidKey));
                matKeys[i] = solidKey;  // "solid:RRGGBB" — survives cache round-trip
            }
        }
    }

    // ── 3. Skin setup — ONE skeleton shared by every skin ────────────────────
    // A character exported from Mixamo / FBX2glTF / Blender is usually several
    // meshes (body, shirt, trousers, shoes, hair, eyes ...), each with its OWN
    // skin object listing the same joints. The old loader only ever read
    // skins[0] and meshes[0], so everything else was dropped or skinned with the
    // wrong bones ("black fragments"). Now: skin 0's joints define bones 0..N-1
    // (unchanged, so animation files keep matching), joints that only later
    // skins have are appended, and every skin gets a joint->bone remap table.
    bool hasSkin = !model.skins.empty();
    std::vector<int> nodeParent(model.nodes.size(), -1);
    for (size_t pni = 0; pni < model.nodes.size(); pni++)
        for (int ch : model.nodes[pni].children)
            if (ch >= 0 && ch < (int)nodeParent.size()) nodeParent[ch] = (int)pni;

    // 1) every distinct joint node, in the order the skins list them
    std::vector<int> jointNodes, jointSkin, jointIdx;
    std::vector<int> nodeSlot(model.nodes.size(), -1);
    for (size_t si = 0; si < model.skins.size(); si++) {
        const tinygltf::Skin& sk_ = model.skins[si];
        for (size_t j = 0; j < sk_.joints.size(); j++) {
            int node = sk_.joints[j];
            if (node < 0 || node >= (int)model.nodes.size() || nodeSlot[node] >= 0) continue;
            nodeSlot[node] = (int)jointNodes.size();
            jointNodes.push_back(node); jointSkin.push_back((int)si); jointIdx.push_back((int)j);
        }
    }
    // 2) order them PARENT BEFORE CHILD. The animator builds bone matrices in one
    //    forward pass and silently treats any bone whose parent comes LATER as a
    //    root (no parent transform) — so a rig whose joint list isn't already
    //    topologically sorted collapses into a pile of body parts at the origin.
    //    (The previous mannequin happened to be sorted; this character isn't
    //    guaranteed to be.)
    std::vector<int> boneOrder; std::vector<char> emitted(jointNodes.size(), 0);
    {
        std::function<void(int)> emit = [&](int slot) {
            if (emitted[slot]) return;
            emitted[slot] = 1;
            for (int pn = nodeParent[jointNodes[slot]]; pn >= 0; pn = nodeParent[pn])
                if (nodeSlot[pn] >= 0) { emit(nodeSlot[pn]); break; }   // nearest joint ancestor first
            boneOrder.push_back(slot);
        };
        for (size_t sl = 0; sl < jointNodes.size(); sl++) emit((int)sl);
    }
    std::vector<int> node2bone(model.nodes.size(), -1);
    std::vector<int> boneNode, boneSkin, boneJoint;         // per bone: glTF node, and where its IBM lives
    for (int slot : boneOrder) {
        if ((int)boneNode.size() >= Anim3D::MAX_BONES) { LOGE("GLTF: more than %d bones — extra joints ignored", Anim3D::MAX_BONES); break; }
        node2bone[jointNodes[slot]] = (int)boneNode.size();
        boneNode.push_back(jointNodes[slot]); boneSkin.push_back(jointSkin[slot]); boneJoint.push_back(jointIdx[slot]);
    }
    std::vector<std::vector<int>> skinToBone(model.skins.size());
    for (size_t si = 0; si < model.skins.size(); si++) {
        const tinygltf::Skin& sk_ = model.skins[si];
        skinToBone[si].assign(sk_.joints.size(), -1);
        for (size_t j = 0; j < sk_.joints.size(); j++) {
            int node = sk_.joints[j];
            if (node >= 0 && node < (int)model.nodes.size()) skinToBone[si][j] = node2bone[node];
        }
    }
    int skinJointCount = (int)boneNode.size();

    // Which skin drives each mesh: the skin of the node that instantiates it.
    std::vector<int>  meshSkin(model.meshes.size(), -1);
    std::vector<int>  meshNode(model.meshes.size(), -1);
    std::vector<bool> meshUsed(model.meshes.size(), false);
    for (size_t ni = 0; ni < model.nodes.size(); ni++) {
        int mi = model.nodes[ni].mesh;
        if (mi < 0 || mi >= (int)model.meshes.size() || meshUsed[mi]) continue;
        meshUsed[mi] = true; meshSkin[mi] = model.nodes[ni].skin; meshNode[mi] = (int)ni;
    }
    // Meshes to load. Skip Mixamo's "*_Joints" helper (joint cylinders, only a
    // skeleton visualisation — see the note below). If nothing references a
    // mesh (odd file), fall back to mesh 0 like before.
    std::vector<int> meshList;
    for (size_t mi = 0; mi < model.meshes.size(); mi++) {
        if (!meshUsed[mi]) continue;
        std::string nm = model.meshes[mi].name;
        for (auto& ch : nm) ch = (char)tolower((unsigned char)ch);
        if (nm.find("joints") != std::string::npos) continue;   // Mixamo "*_Joints" helper mesh
        meshList.push_back((int)mi);
    }
    if (meshList.empty() && !model.meshes.empty()) meshList.push_back(0);
    std::vector<int> matSlotOf(model.materials.size(), -1);   // glTF material -> Mesh::mats slot (deduped)

    // ── 4. Vertex geometry — body mesh ONLY ──────────────────────────────────
    //
    //   Mixamo GLTF exports two meshes:
    //     Mesh 0 = Beta_Surface   -> body skin with correct skinning  <- load
    //     Mesh 1 = Beta_Joints    -> joint cylinder helpers           <- skip
    //
    //   Loading Beta_Joints with Beta_Surface's invBind matrices causes every
    //   joint-cylinder vertex to transform into the wrong bone space, which
    //   spreads them all over the scene -> chicken bones.
    //   The joint cylinders are only a skeleton visualisation tool; they are
    //   never needed in-game.  Loading ONLY mesh 0 fixes the deformation.

    // ── 4. Vertex geometry ────────────────────────────────────────────────────
    // Mesh slot: use gMeshCount when full parse; or the already-prepared slot
    // when geomFromCache (memset/strncpy already done in cache-hit block above).
    Mesh* m = &gMeshes[gMeshCount];
    if (!geomFromCache) {
        memset(m, 0, sizeof(Mesh));
        strncpy(m->file, file, 127);
        stgVertN = 0;
    }

    // Pre-count verts in mesh 0 to allocate skin buffers
    int totalSkinVerts = 0;
    for (int mi_ : meshList) {
        for (const auto& prim : model.meshes[mi_].primitives) {
            auto it = prim.attributes.find("POSITION");
            if (it == prim.attributes.end()) continue;
            if (prim.indices >= 0)
                totalSkinVerts += (int)model.accessors[prim.indices].count;
            else
                totalSkinVerts += (int)model.accessors[it->second].count;
        }
    }
    // The shared staging buffer holds STAGE_FACES vertices. A character with several
    // detailed meshes can need more (this one: ~150k), and the old code silently
    // DROPPED the tail — e.g. the last mesh (eyes / lashes / part of the head).
    // Use a temporary bigger staging buffer for this load when needed.
    int stageCap = STAGE_FACES;
    struct StageGuard { GPUVert* old; GPUVert* big; ~StageGuard() { if (big) { stgVert = old; free(big); } } } stageGuard{ stgVert, nullptr };
    if (!geomFromCache && totalSkinVerts > stageCap && totalSkinVerts <= 4000000) {
        GPUVert* big = (GPUVert*)malloc((size_t)totalSkinVerts * sizeof(GPUVert));
        if (big) {
            stageGuard.big = big; stgVert = big; stageCap = totalSkinVerts;
        }
    }
    if (totalSkinVerts > stageCap) {
        LOGE("GLTF '%s': %d vertices exceeds the staging limit %d — the rest is dropped", file, totalSkinVerts, stageCap);
        totalSkinVerts = stageCap;
    }

    Anim3D::SkinVertex* sverts = nullptr;
    int svi = 0;
    if (hasSkin && totalSkinVerts > 0) {
        // sverts is permanent per-mesh data (assigned to m->skinVerts below).
        // Must NOT use gLoadArena — the load arena is reset after scene load,
        // which would invalidate m->skinVerts and crash on first skin update.
        // gHeap lifetime matches the mesh; freed by destroyMesh → MM_FREE(m->skinVerts).
        sverts = MM_ALLOC_T(Anim3D::SkinVertex, totalSkinVerts);
        if (sverts) memset(sverts, 0, totalSkinVerts * sizeof(Anim3D::SkinVertex));
    }

    for (int mi_ : meshList) {
        const int curSkin_ = meshSkin[mi_];          // -1 = this mesh has no skin
        // Rigid (unskinned) meshes: bake their node transform in, since nothing else will place them. This is needed for a
        // skinned character's rigid parts AND for a plain static model made of several mesh nodes (a weapon: stock, magazine,
        // body, each positioned by its own node) - without it every part sits at its own origin and the model falls apart.
        float rigidM[16]; bool bakeRigid = false;
        if (curSkin_ < 0 && meshNode[mi_] >= 0) {
            _gNodeWorld(model, nodeParent, meshNode[mi_], rigidM);
            bakeRigid = true;
        }
        for (const tinygltf::Primitive& prim : model.meshes[mi_].primitives) {
            if (m->partCount >= MAX_MESH_PARTS) break;

            // Locate attribute accessors
            auto attr = [&](const char* n) -> int {
                auto it = prim.attributes.find(n);
                return (it != prim.attributes.end()) ? it->second : -1;
            };
            int posAcc     = attr("POSITION");
            int normAcc    = attr("NORMAL");
            int uvAcc      = attr("TEXCOORD_0");
            int jointsAcc  = attr("JOINTS_0");
            int weightsAcc = attr("WEIGHTS_0");

            if (posAcc < 0) { LOGE("GLTF prim: no POSITION"); continue; }

            bool primHasSkin = hasSkin && curSkin_ >= 0 && jointsAcc >= 0 && weightsAcc >= 0;
            int  posCount    = (int)model.accessors[posAcc].count;
            int  idxAcc      = prim.indices;
            int  primMat     = prim.material;
            int  partStart   = stgVertN;

            // Accessors for joints/weights (needed inside lambda)
            const tinygltf::Accessor*   jAcc_p = nullptr;
            const tinygltf::Accessor*   wAcc_p = nullptr;
            const tinygltf::BufferView* jBV_p  = nullptr;
            const tinygltf::BufferView* wBV_p  = nullptr;
            const unsigned char*        jBase   = nullptr;
            const unsigned char*        wBase   = nullptr;
            int jStride = 0, wStride = 0;

            if (primHasSkin) {
                jAcc_p = &model.accessors   [jointsAcc];
                wAcc_p = &model.accessors   [weightsAcc];
                jBV_p  = &model.bufferViews [jAcc_p->bufferView];
                wBV_p  = &model.bufferViews [wAcc_p->bufferView];
                jBase  = model.buffers[jBV_p->buffer].data.data()
                         + jBV_p->byteOffset + jAcc_p->byteOffset;
                wBase  = model.buffers[wBV_p->buffer].data.data()
                         + wBV_p->byteOffset + wAcc_p->byteOffset;
                int jCS = tinygltf::GetComponentSizeInBytes(jAcc_p->componentType);
                int wCS = tinygltf::GetComponentSizeInBytes(wAcc_p->componentType);
                jStride = (jBV_p->byteStride > 0) ? (int)jBV_p->byteStride : (jCS * 4);
                wStride = (wBV_p->byteStride > 0) ? (int)wBV_p->byteStride : (wCS * 4);
            }

            auto pushVert = [&](int vi) {
                if (stgVertN >= stageCap) return;
                GPUVert gv = {};

                gv.x  = _accF(model, posAcc,  vi, 0);
                gv.y  = _accF(model, posAcc,  vi, 1);
                gv.z  = _accF(model, posAcc,  vi, 2);

                if (normAcc >= 0) {
                    gv.nx = _accF(model, normAcc, vi, 0);
                    gv.ny = _accF(model, normAcc, vi, 1);
                    gv.nz = _accF(model, normAcc, vi, 2);
                } else { gv.ny = 1.f; }

                if (uvAcc >= 0) {
                    gv.u = _accF(model, uvAcc, vi, 0);
                    // NO V flip: glTF UV (0,0) is the TOP-left of the image, and the
                    // decoded PNG is uploaded top row first, so GL t = glTF v directly.
                    // (The old "1 - v" was correct for OBJ, whose V origin is bottom-left,
                    // and mirrored every glTF texture vertically: the sweater sampled the
                    // face region of the atlas, an ear ended up on the chest, etc.)
                    gv.v = _accF(model, uvAcc, vi, 1);
                }
                if (bakeRigid) {
                    const float* M = rigidM;
                    float px_ = gv.x, py_ = gv.y, pz_ = gv.z, nx_ = gv.nx, ny_ = gv.ny, nz_ = gv.nz;
                    gv.x  = M[0]*px_ + M[4]*py_ + M[8]*pz_  + M[12];
                    gv.y  = M[1]*px_ + M[5]*py_ + M[9]*pz_  + M[13];
                    gv.z  = M[2]*px_ + M[6]*py_ + M[10]*pz_ + M[14];
                    float tx_ = M[0]*nx_ + M[4]*ny_ + M[8]*nz_;
                    float ty_ = M[1]*nx_ + M[5]*ny_ + M[9]*nz_;
                    float tz_ = M[2]*nx_ + M[6]*ny_ + M[10]*nz_;
                    float tl_ = sqrtf(tx_*tx_ + ty_*ty_ + tz_*tz_);
                    if (tl_ > 1e-6f) { gv.nx = tx_/tl_; gv.ny = ty_/tl_; gv.nz = tz_/tl_; }
                }

                // BUG FIX (device-specific "melted"/banded character mesh —
                // renders fine on some GPUs, corrupted on others, e.g.
                // Samsung Galaxy tablets with Mali GPUs): svi (which sizes
                // m->skinVertCount, m->skinnedOut, and the dynVBO GPU buffer
                // — see below) used to only advance for primitives that
                // themselves have JOINTS_0/WEIGHTS_0 data (`primHasSkin`).
                // stgVertN (which sizes m->vertCount, i.e. how many vertices
                // the draw call actually asks the GPU to read) advances for
                // EVERY vertex in the mesh regardless. If this skinned
                // character mesh has even one primitive without its own
                // joint/weight data (common when clothing/accessory pieces
                // get merged into the same glTF mesh without being rigged),
                // svi ends up smaller than stgVertN — meaning the GPU is
                // told to draw more vertices than the dynVBO buffer was
                // ever sized or written for. Reading past the end of a GPU
                // buffer is undefined behaviour: it's exactly the kind of
                // bug that silently reads zeros/garbage on some drivers and
                // visibly corrupts geometry on others, which is why this
                // could plausibly render fine on one device and melt into a
                // banded mess on another despite never having changed.
                //
                // Fix: always write a skin-vertex entry for every pushed
                // vertex when the MESH has skinning (not gated on the
                // PRIMITIVE), so svi and stgVertN always advance together
                // and skinVertCount == vertCount for the whole mesh. For a
                // primitive with no joint/weight data, mark it as unskinned
                // (weight 0) — applySkinning() below now falls back to the
                // bind pose for those, instead of leaving them at the
                // origin or, as here, out of the buffer entirely.
                if (hasSkin && svi < totalSkinVerts) {
                    Anim3D::SkinVertex& sv = sverts[svi];
                    sv.x = gv.x; sv.y = gv.y; sv.z = gv.z;
                    sv.nx= gv.nx;sv.ny= gv.ny;sv.nz= gv.nz;
                    sv.u = gv.u; sv.v = gv.v;

                    if (primHasSkin) {
                        int jCS = tinygltf::GetComponentSizeInBytes(jAcc_p->componentType);
                        int wCS = tinygltf::GetComponentSizeInBytes(wAcc_p->componentType);

                        for (int k = 0; k < 4; k++) {
                            const unsigned char* jp = jBase + vi * jStride + k * jCS;
                            const unsigned char* wp = wBase + vi * wStride + k * wCS;

                            // Joint index
                            int jraw = 0;
                            if (jAcc_p->componentType ==
                                TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE)
                                jraw = *jp;
                            else if (jAcc_p->componentType ==
                                     TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
                                uint16_t s; memcpy(&s, jp, 2); jraw = s;
                            }

                            // Weight
                            float w = 0.f;
                            if (wAcc_p->componentType ==
                                TINYGLTF_COMPONENT_TYPE_FLOAT)
                                memcpy(&w, wp, 4);
                            else if (wAcc_p->componentType ==
                                     TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE)
                                w = *wp / 255.f;
                            else if (wAcc_p->componentType ==
                                     TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) {
                                uint16_t s; memcpy(&s, wp, 2); w = s / 65535.f;
                            }

                            // joint index is local to THIS mesh's skin -> shared bone index
                            const std::vector<int>& j2b = skinToBone[curSkin_];
                            sv.boneIdx[k] = (jraw >= 0 && jraw < (int)j2b.size()) ? j2b[jraw] : -1;
                            sv.weight [k] = w;
                        }
                    } else {
                        // This primitive has no joint/weight data of its own —
                        // still occupies a slot (keeping svi in lockstep with
                        // stgVertN), but with zero weight everywhere so
                        // applySkinning() renders it at its bind pose.
                        for (int k = 0; k < 4; k++) { sv.boneIdx[k] = -1; sv.weight[k] = 0.f; }
                    }
                    svi++;
                }
                if (!geomFromCache)
                    stgVert[stgVertN++] = gv;   // skip when geomFromCache below
            };

            if (idxAcc >= 0) {
                int cnt = (int)model.accessors[idxAcc].count;
                for (int i = 0; i < cnt; i++)
                    pushVert((int)_accU(model, idxAcc, i));
            } else {
                for (int vi = 0; vi < posCount; vi++) pushVert(vi);
            }

            // Register material + part — skip when geomFromCache (already set from .mdl)
            if (!geomFromCache) {
                int partCount = stgVertN - partStart;
                if (partCount <= 0) continue;

                int matSlot = -1;
                if (primMat >= 0 && primMat < (int)matTex.size()) {
                    if (matSlotOf[primMat] >= 0) {
                        matSlot = matSlotOf[primMat];            // same material as an earlier primitive
                    } else if (m->matCount < MAX_MESH_MATS) {
                        matSlot = m->matCount;
                        m->mats[matSlot].tex = matTex[primMat];
                        // Store matKeys[primMat] — the exact same key used above
                        // (either imgKeys[src] or "solid:RRGGBB").
                        if (primMat < (int)matKeys.size() && !matKeys[primMat].empty()) {
                            strncpy(m->mats[matSlot].name, matKeys[primMat].c_str(), 63);
                            m->mats[matSlot].name[63] = '\0';
                        }
                        // Hair / lashes / cloth are usually alpha-tested and double sided.
                        const tinygltf::Material& gm = model.materials[primMat];
                        m->mats[matSlot].alphaCut    = (gm.alphaMode == "MASK") ? (gm.alphaCutoff > 0.0 ? (float)gm.alphaCutoff : 0.5f)
                                                     : (gm.alphaMode == "BLEND") ? 0.3f : 0.f;
                        m->mats[matSlot].doubleSided = gm.doubleSided;
                        matSlotOf[primMat] = matSlot;
                        m->matCount++;
                    }
                }
                m->parts[m->partCount++] = { partStart, partCount, matSlot };

            }
        }
    }

    // Sections 5-8 skipped when geomFromCache — geometry already built from .mdl cache.
    if (!geomFromCache) {
        if (!stgVertN) {
            LOGE("GLTF zero verts '%s'", file);
            if (sverts) { MM_FREE(sverts); sverts = nullptr; }
            return -1;
        }

        // ── 5. Pivot ─────────────────────────────────────────────────────────
        // alpha:pivot="center" (MeshInstance): the bounding-box centre becomes the origin, on all three axes.
        // Default: ground-pin, lowest Y = 0.
        if (gGltfPivotCenter) {
            float lo[3] = { stgVert[0].x, stgVert[0].y, stgVert[0].z }, hi[3] = { lo[0], lo[1], lo[2] };
            for (int i = 1; i < stgVertN; i++) {
                lo[0] = std::min(lo[0], stgVert[i].x); hi[0] = std::max(hi[0], stgVert[i].x);
                lo[1] = std::min(lo[1], stgVert[i].y); hi[1] = std::max(hi[1], stgVert[i].y);
                lo[2] = std::min(lo[2], stgVert[i].z); hi[2] = std::max(hi[2], stgVert[i].z);
            }
            const float cx = (lo[0]+hi[0])*0.5f, cy = (lo[1]+hi[1])*0.5f, cz = (lo[2]+hi[2])*0.5f;
            for (int i = 0; i < stgVertN; i++) { stgVert[i].x -= cx; stgVert[i].y -= cy; stgVert[i].z -= cz; }
            if (sverts) for (int i = 0; i < svi; i++) { sverts[i].x -= cx; sverts[i].y -= cy; sverts[i].z -= cz; }
        }
        float minY = gGltfPivotCenter ? 0.f : stgVert[0].y;
        if (!gGltfPivotCenter)
        for (int i = 1; i < stgVertN; i++)
            if (stgVert[i].y < minY) minY = stgVert[i].y;
        if (minY != 0.f) {
            for (int i = 0;  i < stgVertN; i++) stgVert[i].y -= minY;
            if (sverts) for (int i = 0; i < svi; i++) sverts[i].y -= minY;
        }

        // ── 6. AABB ───────────────────────────────────────────────────────────
        m->aabbMin = m->aabbMax = { stgVert[0].x, stgVert[0].y, stgVert[0].z };
        for (int i = 1; i < stgVertN; i++) {
            if (stgVert[i].x < m->aabbMin.x) m->aabbMin.x = stgVert[i].x;
            if (stgVert[i].y < m->aabbMin.y) m->aabbMin.y = stgVert[i].y;
            if (stgVert[i].z < m->aabbMin.z) m->aabbMin.z = stgVert[i].z;
            if (stgVert[i].x > m->aabbMax.x) m->aabbMax.x = stgVert[i].x;
            if (stgVert[i].y > m->aabbMax.y) m->aabbMax.y = stgVert[i].y;
            if (stgVert[i].z > m->aabbMax.z) m->aabbMax.z = stgVert[i].z;
        }


        // ── 7. Collision tris ─────────────────────────────────────────────────
        m->triCount = stgVertN / 3;
        m->ctris = MM_ALLOC_T(TDWorld::ColTri, m->triCount);
        for (int i = 0; i < m->triCount; i++)
            m->ctris[i] = {
                { stgVert[i*3+0].x, stgVert[i*3+0].y, stgVert[i*3+0].z },
                { stgVert[i*3+1].x, stgVert[i*3+1].y, stgVert[i*3+1].z },
                { stgVert[i*3+2].x, stgVert[i*3+2].y, stgVert[i*3+2].z }
            };

        // ── 8. CPU copy + static VBO ──────────────────────────────────────────
        m->cpuVerts = MM_ALLOC_T(GPUVert, stgVertN);
        memcpy(m->cpuVerts, stgVert, stgVertN * sizeof(GPUVert));
        glGenBuffers(1, &m->vbo);
        glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
        glBufferData(GL_ARRAY_BUFFER, stgVertN * (int)sizeof(GPUVert),
                     stgVert, GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        m->vertCount = stgVertN;
    } // end !geomFromCache geometry sections

    // ── 9. Skeleton + Animations ──────────────────────────────────────────────
    if (hasSkin && svi > 0 && skinJointCount > 0) {
        m->skinVerts     = sverts;
        m->skinVertCount = svi;
        m->skinnedOut    = MM_ALLOC_T(float, svi * 8);

        // Build Skeleton from skin joints
        Anim3D::Skeleton* sk = MM_ALLOC_T(Anim3D::Skeleton, 1);
        if (!sk) { MM_LOGE("OOM Skeleton"); return -1; }
        memset(sk, 0, sizeof(Anim3D::Skeleton));
        sk->boneCount = skinJointCount;
        sk->rootAncRot[0] = sk->rootAncRot[1] = sk->rootAncRot[2] = 0.f; sk->rootAncRot[3] = 1.f;
        Anim3D::mat4Identity(&sk->rootAncTransform);
        for (int bi = 0; bi < skinJointCount; bi++) {          // first root bone's non-bone ancestors
            int pn = nodeParent[boneNode[bi]];
            bool isRoot = true;
            for (int a = pn; a >= 0; a = nodeParent[a]) if (node2bone[a] >= 0) { isRoot = false; break; }
            if (!isRoot || pn < 0) continue;
            float A[16]; _gNodeWorld(model, nodeParent, pn, A);
            memcpy(sk->rootAncTransform.m, A, sizeof(A));
            GQ q = _gMatToQuat(A);
            sk->rootAncRot[0] = q.x; sk->rootAncRot[1] = q.y; sk->rootAncRot[2] = q.z; sk->rootAncRot[3] = q.w;
            break;
        }

        for (int bi = 0; bi < skinJointCount; bi++) {
            int ni = boneNode[bi];
            Anim3D::Bone&           bone = sk->bones[bi];
            const tinygltf::Node&   gn   = model.nodes[ni];

            strncpy(bone.name, gn.name.empty() ? "Bone" : gn.name.c_str(), 63);

            // Rest TRS. Some exporters write a joint's transform as a 4x4 "matrix"
            // instead of translation/rotation/scale — decompose that too.
            float rt[3] = {0,0,0}, rr[4] = {0,0,0,1}, rs[3] = {1,1,1};
            _gNodeRestTRS(gn, rt, rr, rs);
            bone.restT = Anim3D::Vec3{ rt[0], rt[1], rt[2] };
            bone.restR = Anim3D::Quat{ rr[0], rr[1], rr[2], rr[3] };
            bone.restS = Anim3D::Vec3{ rs[0], rs[1], rs[2] };

            // Parent = nearest ANCESTOR that is also a bone (bones are ordered
            // parent-before-child above, so parentIdx < bi always holds).
            bone.parentIdx = -1;
            for (int pn = nodeParent[ni]; pn >= 0; pn = nodeParent[pn])
                if (node2bone[pn] >= 0) { bone.parentIdx = node2bone[pn]; break; }

            // Inverse bind matrix
            Anim3D::mat4Identity(&bone.invBind);
            {
                const tinygltf::Skin& bs = model.skins[boneSkin[bi]];
                int ibAcc = bs.inverseBindMatrices;
                int ji    = boneJoint[bi];
                if (ibAcc >= 0 && ji < (int)model.accessors[ibAcc].count) {
                    for (int k = 0; k < 16; k++)
                        bone.invBind.m[k] = _accF(model, ibAcc, ji, k);
                }
            }
        }

        // ── Diagnostics (read these in logcat if a character still looks wrong) ──
        {
            int nonTopo = 0;
            for (int bi = 0; bi < skinJointCount; bi++)
                if (sk->bones[bi].parentIdx >= bi) nonTopo++;
            int roots = 0; for (int bi = 0; bi < skinJointCount; bi++) if (sk->bones[bi].parentIdx < 0) roots++;
            // Non-joint ancestors of the root bone(s) (e.g. an "Armature" node). The
            // engine does not apply their transform; log it so a non-identity one is visible.
            for (int bi = 0; bi < skinJointCount; bi++) {
                if (sk->bones[bi].parentIdx >= 0) continue;
                int pn = nodeParent[boneNode[bi]];
                if (pn < 0) continue;
                float A[16]; _gNodeWorld(model, nodeParent, pn, A);
                float sx = sqrtf(A[0]*A[0]+A[1]*A[1]+A[2]*A[2]);
                float sy = sqrtf(A[4]*A[4]+A[5]*A[5]+A[6]*A[6]);
                float sz = sqrtf(A[8]*A[8]+A[9]*A[9]+A[10]*A[10]);
                bool ident = fabsf(sx-1)<1e-4f && fabsf(sy-1)<1e-4f && fabsf(sz-1)<1e-4f &&
                             fabsf(A[12])<1e-4f && fabsf(A[13])<1e-4f && fabsf(A[14])<1e-4f &&
                             fabsf(A[1])<1e-4f && fabsf(A[2])<1e-4f && fabsf(A[4])<1e-4f && fabsf(A[6])<1e-4f && fabsf(A[8])<1e-4f && fabsf(A[9])<1e-4f;
            }
            // Bind pose sanity: with rest TRS chain * inverse-bind every bone should be identity.
            float worst = 0.f; int worstBone = -1;
            Anim3D::Mat4 bw[Anim3D::MAX_BONES];
            for (int bi = 0; bi < skinJointCount; bi++) {
                Anim3D::Mat4 local;
                Anim3D::mat4FromSRT(&local, sk->bones[bi].restS, sk->bones[bi].restR, sk->bones[bi].restT);
                if (sk->bones[bi].parentIdx < 0)
                    Anim3D::mat4Mul(&bw[bi], &sk->rootAncTransform, &local);
                else if (sk->bones[bi].parentIdx >= bi)
                    bw[bi] = local;
                else
                    Anim3D::mat4Mul(&bw[bi], &bw[sk->bones[bi].parentIdx], &local);
                Anim3D::Mat4 sm; Anim3D::mat4Mul(&sm, &bw[bi], &sk->bones[bi].invBind);
                for (int k = 0; k < 16; k++) {
                    float d = fabsf(sm.m[k] - ((k % 5 == 0) ? 1.f : 0.f));
                    if (d > worst) { worst = d; worstBone = bi; }
                }
            }
            if (worst > 0.01f)
                LOGW("GLTF '%s': rest pose x inverse-bind is not identity — the model will not match its bind pose (armature transform or unit mismatch)", file);
        }

        // All skins are assumed to share one bind space (same inverse-bind matrix
        // for the same joint). Warn if a file breaks that — meshes would look
        // sheared/offset, and this line says why.
        {
            float worst = 0.f; int bad = 0;
            for (size_t si = 1; si < model.skins.size(); si++) {
                const tinygltf::Skin& sk2 = model.skins[si];
                if (sk2.inverseBindMatrices < 0) continue;
                for (size_t j = 0; j < sk2.joints.size() && j < skinToBone[si].size(); j++) {
                    int b = skinToBone[si][j];
                    if (b < 0 || j >= model.accessors[sk2.inverseBindMatrices].count) continue;
                    float d = 0.f;
                    for (int k = 0; k < 16; k++)
                        d = fmaxf(d, fabsf(_accF(model, sk2.inverseBindMatrices, (int)j, k) - sk->bones[b].invBind.m[k]));
                    if (d > 1e-3f) { bad++; if (d > worst) worst = d; }
                }
            }
            if (bad) LOGW("GLTF '%s': %d joint inverse-bind matrices differ between skins (max %.4f) - meshes may look offset", file, bad, worst);
        }

        // Build Animator and bake all animation clips
        Anim3D::Animator* an = MM_ALLOC_T(Anim3D::Animator, 1);
        Anim3D::initAnimator(an, sk);
        // Rest-pose skin matrices, so a SKIN-ONLY file (no animation) renders
        // correctly, and the T-pose debug view has real matrices.
        Anim3D::computeBindPose(an);
        // Bounding box IN SKINNED SPACE. The raw vertex bounds computed earlier are in
        // the mesh's file units, but the skin matrices can carry a scale (this rig:
        // vertices in metres, root node scale 0.01, so rest-chain * inverse-bind = 100*I
        // and the animated character comes out in centimetres). Frustum culling, shadow
        // culling and the camera spring arm all use this box; with the raw one the
        // character's culling sphere was ~1.7 cm wide and it vanished whenever the
        // camera looked away from its feet.
        {
            float* tmp = MM_ALLOC_T(float, svi * 8);
            if (tmp) {
                Anim3D::applySkinning(an, sverts, svi, tmp);
                float mn[3] = {  1e30f,  1e30f,  1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
                for (int i = 0; i < svi; i++)
                    for (int k = 0; k < 3; k++) {
                        float v = tmp[i*8 + k];
                        if (v < mn[k]) mn[k] = v;
                        if (v > mx[k]) mx[k] = v;
                    }
                MM_FREE(tmp);
                if (mx[0] >= mn[0]) {
                    m->aabbMin = { mn[0], mn[1], mn[2] };
                    m->aabbMax = { mx[0], mx[1], mx[2] };
                }
            }
        }

        const float FPS = 30.f;

        for (const tinygltf::Animation& tgAnim : model.animations) {
            if (an->clipCount >= Anim3D::MAX_CLIPS) break;

            // Find total duration (max input accessor time)
            float maxT = 0.f;
            for (const tinygltf::AnimationSampler& smp : tgAnim.samplers) {
                int ia = smp.input;
                if (ia < 0 || ia >= (int)model.accessors.size()) continue;
                int cnt = (int)model.accessors[ia].count;
                // Input is FLOAT SCALAR times; read directly from buffer
                const tinygltf::Accessor&   ac = model.accessors[ia];
                const tinygltf::BufferView& bv = model.bufferViews[ac.bufferView];
                const float* times = (const float*)(
                    model.buffers[bv.buffer].data.data()
                    + bv.byteOffset + ac.byteOffset);
                for (int k = 0; k < cnt; k++)
                    if (times[k] > maxT) maxT = times[k];
            }

            int fc = (int)(maxT * FPS) + 2;
            if (fc > Anim3D::MAX_KEYFRAMES) fc = Anim3D::MAX_KEYFRAMES;
            if (fc < 1) continue;

            Anim3D::AnimClip& clip = an->clips[an->clipCount];
            memset(&clip, 0, sizeof(clip));
            clip.keys = nullptr;  // explicit: memset zeros the pointer, confirm null
            strncpy(clip.name,
                    tgAnim.name.empty() ? "Anim" : tgAnim.name.c_str(), 63);
            clip.fps        = FPS;
            clip.frameCount = fc;
            clip.loop       = true;
            clip.boneCount  = skinJointCount;
            clip.keys       = nullptr;
            if (!clip.allocKeys()) {
                LOGE("GLTF: allocKeys failed clip='%s' bones=%d frames=%d",
                     clip.name, skinJointCount, fc);
                continue;
            }


            // Linearly sample each bone's T/R/S channels at every frame time
            for (int bi = 0; bi < skinJointCount; bi++) {
                int nodeIdx = boneNode[bi];
                int chT = -1, chR = -1, chS = -1;

                for (int ci = 0; ci < (int)tgAnim.channels.size(); ci++) {
                    const tinygltf::AnimationChannel& ch = tgAnim.channels[ci];
                    if (ch.target_node != nodeIdx) continue;
                    if      (ch.target_path == "translation") chT = ci;
                    else if (ch.target_path == "rotation")    chR = ci;
                    else if (ch.target_path == "scale")       chS = ci;
                }

                // Helper: sample nC-float channel at time t_
                auto smpCh = [&](int ci, int nC, float* out) -> bool {
                    if (ci < 0) return false;
                    const tinygltf::AnimationChannel& ch = tgAnim.channels[ci];
                    if (ch.sampler < 0 ||
                        ch.sampler >= (int)tgAnim.samplers.size()) return false;
                    const tinygltf::AnimationSampler& smp = tgAnim.samplers[ch.sampler];
                    int ia = smp.input, oa = smp.output;
                    if (ia < 0 || oa < 0) return false;
                    int cnt = (int)model.accessors[ia].count;
                    if (cnt <= 0) return false;

                    // Locate surrounding keyframe pair (linear search is fine
                    // for baking; this runs offline at load time)
                    // Note: _accF reads a scalar at elemIdx=k, component=0
                    int f0 = cnt - 1, f1 = cnt - 1;
                    // (t_ is captured from the outer lambda below)
                    return true; // will be called with correct t_; see below
                    (void)f0; (void)f1;
                };
                (void)smpCh; // suppress warning; we use the inline version below

                for (int fi = 0; fi < fc; fi++) {
                    float t_ = (float)fi / FPS;
                    Anim3D::Keyframe& kf = clip.kf(bi, fi);

                    // Per-channel inline sampler
                    auto sample = [&](int ci, int nC, float* out) {
                        if (ci < 0) return;
                        const tinygltf::AnimationChannel& ch = tgAnim.channels[ci];
                        if (ch.sampler < 0 ||
                            ch.sampler >= (int)tgAnim.samplers.size()) return;
                        const tinygltf::AnimationSampler& smp =
                            tgAnim.samplers[ch.sampler];
                        int ia = smp.input, oa = smp.output;
                        if (ia < 0 || oa < 0) return;
                        int cnt = (int)model.accessors[ia].count;
                        if (cnt <= 0) return;

                        // Find bracketing frames
                        int f0 = cnt - 1, f1 = cnt - 1;
                        for (int k = 0; k < cnt; k++) {
                            float tt = _accF(model, ia, k, 0);
                            if (tt <= t_) f0 = k;
                            if (tt >  t_) { f1 = k; break; }
                        }
                        float t0 = _accF(model, ia, f0, 0);
                        float t1 = _accF(model, ia, f1, 0);
                        float frac = (t1 > t0) ? (t_ - t0) / (t1 - t0) : 0.f;
                        if (frac < 0.f) frac = 0.f;
                        if (frac > 1.f) frac = 1.f;

                        // Quaternions: interpolate along the SHORTEST arc (q and -q are the
                        // same rotation; lerping across the sign flip collapses the limb).
                        float sgn = 1.f;
                        if (nC == 4) {
                            float d = 0.f;
                            for (int k = 0; k < 4; k++) d += _accF(model, oa, f0, k) * _accF(model, oa, f1, k);
                            if (d < 0.f) sgn = -1.f;
                        }
                        for (int k = 0; k < nC; k++) {
                            float va = _accF(model, oa, f0, k);
                            float vb = _accF(model, oa, f1, k) * sgn;
                            out[k] = va + (vb - va) * frac;
                        }
                    };

                    // Translation
                    float tv[3] = { sk->bones[bi].restT.x,
                                    sk->bones[bi].restT.y,
                                    sk->bones[bi].restT.z };
                    sample(chT, 3, tv);
                    kf.t = { tv[0], tv[1], tv[2] };

                    // Rotation
                    float rv[4] = { sk->bones[bi].restR.x, sk->bones[bi].restR.y,
                                    sk->bones[bi].restR.z, sk->bones[bi].restR.w };
                    sample(chR, 4, rv);
                    // Re-normalise quaternion (removes float accumulation error)
                    float ql = sqrtf(rv[0]*rv[0]+rv[1]*rv[1]+
                                     rv[2]*rv[2]+rv[3]*rv[3]);
                    if (ql > 1e-6f) {
                        rv[0]/=ql; rv[1]/=ql; rv[2]/=ql; rv[3]/=ql;
                    }
                    // Keep consecutive baked frames in the same hemisphere so the
                    // runtime nlerp between them never takes the long way round.
                    if (fi > 0) {
                        const Anim3D::Quat& pq = clip.kf(bi, fi - 1).r;
                        if (pq.x*rv[0] + pq.y*rv[1] + pq.z*rv[2] + pq.w*rv[3] < 0.f) {
                            rv[0] = -rv[0]; rv[1] = -rv[1]; rv[2] = -rv[2]; rv[3] = -rv[3];
                        }
                    }
                    kf.r = { rv[0], rv[1], rv[2], rv[3] };

                    // Scale
                    float sv2[3] = { sk->bones[bi].restS.x,
                                     sk->bones[bi].restS.y,
                                     sk->bones[bi].restS.z };
                    sample(chS, 3, sv2);
                    kf.s = { sv2[0], sv2[1], sv2[2] };
                }
            }

            an->clipCount++;
        }

        if (an->clipCount > 0)
            Anim3D::play(an, an->clips[0].name);

        m->skeleton  = sk;
        m->animator  = an;

        glGenBuffers(1, &m->dynVBO);
        glBindBuffer(GL_ARRAY_BUFFER, m->dynVBO);
        glBufferData(GL_ARRAY_BUFFER,
                     svi * 8 * (int)sizeof(float), nullptr, GL_DYNAMIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);

    } else {
        // No skin — sverts was never allocated; nothing to free.
        sverts = nullptr;
    }

    LOGI("GLTF '%s': %d verts, %d parts, %d mats",
         file, stgVertN, m->partCount, m->matCount);

    // ── Persist mesh data to disk cache for fast reload next launch ───────────
    // Saves vertex data + material texFile paths to a .mdl binary.
    // On next launch the cache-hit path (top of this function) skips the full
    // tinygltf parse and re-uploads textures by cacheKey via _uploadTexCached.
    {
        CachedMesh cm;
        cm.vertCount     = stgVertN;
        cm.skinVertCount = 0;        // skin verts are in gHeap, not GPUVert format
        cm.partCount     = m->partCount;
        cm.matCount      = m->matCount;
        CachedVert*     cv   = MM_ALLOC_T(CachedVert,     stgVertN);
        CachedMeshPart* cp   = MM_ALLOC_T(CachedMeshPart, m->partCount > 0 ? m->partCount : 1);
        CachedMat*      cmat = MM_ALLOC_T(CachedMat,      m->matCount  > 0 ? m->matCount  : 1);
        if (cv && cp && cmat) {
            for (int i = 0; i < stgVertN; i++)
                cv[i] = { stgVert[i].x, stgVert[i].y, stgVert[i].z,
                          stgVert[i].nx,stgVert[i].ny,stgVert[i].nz,
                          stgVert[i].u, stgVert[i].v };
            for (int i = 0; i < m->partCount; i++)
                cp[i] = { m->parts[i].start, m->parts[i].count, m->parts[i].mat };
            for (int i = 0; i < m->matCount; i++) {
                memset(&cmat[i], 0, sizeof(CachedMat));
                // mats[i].name was set above to the cacheKey used by _uploadTexCached
                strncpy(cmat[i].texFile, m->mats[i].name, 127);
                cmat[i].texFile[127] = '\0';
                cmat[i].texId = 0;   // GL IDs are session-specific, never persist
            }
            cm.verts = cv; cm.skinVerts = nullptr; cm.parts = cp; cm.mats = cmat;
            if (kGltfMeshCache) AssetCache_saveMesh(file, &cm);
        }
        MM_FREE(cv); MM_FREE(cp); MM_FREE(cmat);
    }

    return gMeshCount++;
}

// =============================================================================
// API_loadGLTFAnim — load animation clips from an animation-only GLTF/GLB and
//                    graft them onto an existing mesh's Animator.
// =============================================================================
//
// Use this to load Mixamo "Without Skin" exports (animation-only files).
// The target mesh must already have a Skeleton (loaded with the base GLTF mesh).
// Matching is by bone NAME — bones in the anim file that share a name with a
// bone in the target skeleton are mapped; extra bones are silently ignored.
//
// Example:
//   int meshIdx = API_loadGLTFMesh("Animation/Walking.gltf");
//   API_loadGLTFAnim("Animation/Running.gltf", meshIdx);   // adds "Running" clip
//   API_loadGLTFAnim("Animation/Jump.gltf",    meshIdx);   // adds "Jump" clip
//
// Returns: number of new clips added (0 on failure).
// =============================================================================
// Canonical bone key for name matching between DIFFERENT files/rigs:
// lower-case, the namespace prefix up to the last ':' or '|' dropped
// ("mixamorig9:Hips" == "mixamorig:Hips" == "Hips"), a leading "mixamorig"
// (+digits) dropped, and every non-alphanumeric character removed
// ("Left_Arm" == "LeftArm" == "left arm").
static void _gBoneKey(const char* name, char* out, size_t cap) {
    if (!name) name = "";
    const char* p = name;
    for (const char* q = name; *q; q++) if (*q == ':' || *q == '|') p = q + 1;
    size_t o = 0;
    for (; *p && o + 1 < cap; p++) {
        if (isalnum((unsigned char)*p)) out[o++] = (char)tolower((unsigned char)*p);
    }
    out[o] = '\0';
    if (strncmp(out, "mixamorig", 9) == 0) {           // bare "mixamorigHips" without a colon
        size_t k = 9; while (out[k] >= '0' && out[k] <= '9') k++;
        memmove(out, out + k, strlen(out + k) + 1);
    }
}

static int _loadGLTFAnimImpl(const char* animFile, int targetMeshIdx,
                             const char* onlySource = nullptr, const char* newName = nullptr,
                             float speed = 1.f, int loopMode = -1,
                             int transMode = 0, bool useScale = false, int rotMode = 0)
{
    // rotMode 0 "retarget" (default): rotations are re-based in WORLD space onto this
    //   skeleton's rest pose, so an animation from a rig whose bones/armature are
    //   oriented differently (Blender Z-up armature, A-pose vs T-pose, ...) still
    //   comes out upright and undistorted. Identical rigs give identical results.
    // rotMode 1 "local": copy each bone's local rotation as-is (only for animations
    //   made for exactly this skeleton).
    // Retargeting (an animation from a DIFFERENT file/character onto this skeleton):
    //   transMode 0 "root" (default)  ROTATIONS drive every bone; only the root (hips) also
    //                                 takes the file's translation (scaled by the hip-height
    //                                 ratio) — the standard way to retarget between characters.
    //                                 Every other bone keeps THIS skeleton's own bone lengths.
    //   transMode 1 "all"             use the file's translations for every bone (only right
    //                                 when the animation was made for exactly this skeleton).
    //   transMode 2 "none"            rotation only, root included (in-place animation).
    //   useScale  false (default)     ignore the file's scale channels (rest scale is kept).
    // Why: applying another character's per-bone translations / scales stretches limbs —
    // hands and fingers ended up several times too long with a Mixamo "Gunplay" clip.
    if (targetMeshIdx < 0 || targetMeshIdx >= gMeshCount) {
        LOGE("[AnimLoad] invalid meshIdx %d", targetMeshIdx);
        return 0;
    }
    Mesh* m = &gMeshes[targetMeshIdx];
    if (!m->animator || !m->skeleton) {
        LOGE("[AnimLoad] mesh %d has no skeleton/animator — load base GLTF first",
             targetMeshIdx);
        return 0;
    }
    Anim3D::Animator* an = m->animator;
    Anim3D::Skeleton* sk = m->skeleton;
    if (an->clipCount >= Anim3D::MAX_CLIPS) {
        LOGE("[AnimLoad] MAX_CLIPS reached on mesh %d", targetMeshIdx);
        return 0;
    }

    // ── Parse GLTF with tinygltf ──────────────────────────────────────────────
    tinygltf::TinyGLTF loader;
    tinygltf::Model    model;
    std::string        err, warn;

    tinygltf::FsCallbacks fs = {};
    fs.FileExists     = _tg_FileExists;
    fs.ExpandFilePath = _tg_ExpandFilePath;
    fs.ReadWholeFile  = _tg_ReadWholeFile;
    fs.WriteWholeFile = _tg_WriteWholeFile;
    loader.SetFsCallbacks(fs);

    // Detect format and set baseDir for .bin files
    char baseDir[256] = "";
    const char* lastSlash = strrchr(animFile, '/');
    if (lastSlash) {
        size_t len = (size_t)(lastSlash - animFile) + 1;
        if (len < sizeof(baseDir)) { memcpy(baseDir, animFile, len); baseDir[len] = '\0'; }
    }
    API_setGLTFBaseDir(baseDir);

    bool isGLB = false;
    { const char* dot = strrchr(animFile, '.'); if (dot && !strcasecmp(dot, ".glb")) isGLB = true; }

    bool ok = false;
    if (isGLB) {
        std::vector<unsigned char> raw; std::string loadErr;
        if (!_tg_ReadWholeFile(&raw, &loadErr, std::string(animFile), nullptr)) {
            LOGE("[AnimLoad] cannot open '%s'", animFile);
            API_setGLTFBaseDir(""); return 0;
        }
        ok = loader.LoadBinaryFromMemory(&model, &err, &warn,
                                          raw.data(), (unsigned int)raw.size(),
                                          std::string(baseDir));
    } else {
        std::vector<unsigned char> gltfBytes; std::string readErr;
        if (!_tg_ReadWholeFile(&gltfBytes, &readErr, std::string(animFile), nullptr)) {
            LOGE("[AnimLoad] cannot open '%s'", animFile);
            API_setGLTFBaseDir(""); return 0;
        }
        ok = loader.LoadASCIIFromString(&model, &err, &warn,
                                         reinterpret_cast<const char*>(gltfBytes.data()),
                                         (unsigned int)gltfBytes.size(),
                                         std::string(baseDir));
    }
    API_setGLTFBaseDir("");

    if (!ok) { LOGE("[AnimLoad] parse FAILED '%s': %s", animFile, err.c_str()); return 0; }
    if (model.animations.empty()) { LOGI("[AnimLoad] '%s' has no animations", animFile); return 0; }

    // ── Retarget by BONE NAME ────────────────────────────────────────────────
    // The animation file may have ANY number of bones, in ANY order, under a
    // different naming prefix, and the target mesh's skeleton may have a
    // different count too. Every bone whose (normalised) name matches is
    // animated; target bones the file doesn't know keep their rest pose; file
    // bones the target doesn't have are ignored.
    std::vector<std::string> tgtKey(sk->boneCount);
    for (int bi = 0; bi < sk->boneCount; bi++) {
        char k[96]; _gBoneKey(sk->bones[bi].name, k, sizeof(k)); tgtKey[bi] = k;
    }
    std::vector<int> animJointNode(sk->boneCount, -1);       // target bone -> node in this file
    std::vector<int> animNodeToBone(model.nodes.size(), -1); // node in this file -> target bone
    int matchedExact = 0, matchedKey = 0;
    // Pass 1: exact name. Pass 2: normalised key.
    for (int pass = 0; pass < 2; pass++) {
        for (int ni = 0; ni < (int)model.nodes.size(); ni++) {
            if (animNodeToBone[ni] >= 0) continue;
            const std::string& nodeName = model.nodes[ni].name;
            if (nodeName.empty()) continue;
            char nk[96]; if (pass == 1) _gBoneKey(nodeName.c_str(), nk, sizeof(nk));
            for (int bi = 0; bi < sk->boneCount; bi++) {
                if (animJointNode[bi] >= 0) continue;
                bool hit = (pass == 0) ? (nodeName == sk->bones[bi].name)
                                       : (nk[0] && tgtKey[bi] == nk);
                if (hit) {
                    animJointNode[bi] = ni; animNodeToBone[ni] = bi;
                    if (pass == 0) matchedExact++; else matchedKey++;
                    break;
                }
            }
        }
    }
    int matched = matchedExact + matchedKey;
    if (matched == 0) {
        LOGE("[AnimLoad] '%s': NO bone name matches the skeleton of mesh %d (target has e.g. '%s'; file has e.g. '%s')",
             animFile, targetMeshIdx, sk->boneCount ? sk->bones[0].name : "?",
             model.nodes.empty() ? "?" : model.nodes[0].name.c_str());
        return 0;
    }
    {
        char list[256] = ""; int shown = 0;
        for (int bi = 0; bi < sk->boneCount && shown < 6; bi++)
            if (animJointNode[bi] < 0) { strncat(list, sk->bones[bi].name, sizeof(list) - strlen(list) - 3); strncat(list, " ", sizeof(list) - strlen(list) - 1); shown++; }
    }

    // Unit / size difference between the two rigs (e.g. metres vs centimetres):
    // compare the rest-pose bone lengths of the matched bones and scale the
    // file's translation channels to fit the target skeleton.
    float transScale = 1.f;
    {
        double sumT = 0.0, sumA = 0.0;
        for (int bi = 0; bi < sk->boneCount; bi++) {
            int ni = animJointNode[bi]; if (ni < 0) continue;
            if (sk->bones[bi].parentIdx < 0) continue;          // skip the root (its translation is world motion)
            float at[3], aq[4], as_[3]; _gNodeRestTRS(model.nodes[ni], at, aq, as_);
            const Anim3D::Vec3& tt = sk->bones[bi].restT;
            sumA += sqrt((double)at[0]*at[0] + (double)at[1]*at[1] + (double)at[2]*at[2]);
            sumT += sqrt((double)tt.x*tt.x + (double)tt.y*tt.y + (double)tt.z*tt.z);
        }
        if (sumA > 1e-9 && sumT > 1e-9) {
            transScale = (float)(sumT / sumA);
            if (fabsf(transScale - 1.f) < 0.02f) transScale = 1.f;
        }
    }

    // Hip-height ratio for the ROOT bone's translation (world motion / body height).
    float rootScale = transScale;
    for (int bi = 0; bi < sk->boneCount; bi++) {
        if (sk->bones[bi].parentIdx >= 0 || animJointNode[bi] < 0) continue;
        float at[3], aq[4], as_[3]; _gNodeRestTRS(model.nodes[animJointNode[bi]], at, aq, as_);
        const Anim3D::Vec3& tt = sk->bones[bi].restT;
        double la = sqrt((double)at[0]*at[0] + (double)at[1]*at[1] + (double)at[2]*at[2]);
        double lt = sqrt((double)tt.x*tt.x + (double)tt.y*tt.y + (double)tt.z*tt.z);
        if (la > 1e-6 && lt > 1e-6) { rootScale = (float)(lt / la); if (fabsf(rootScale - 1.f) < 0.02f) rootScale = 1.f; }
        break;
    }

    // ── World-space rotation retargeting data ────────────────────────────────
    const bool retargetRot = (rotMode == 0);
    const size_t nN = model.nodes.size();
    std::vector<int> animParent(nN, -1);
    for (size_t pni = 0; pni < nN; pni++)
        for (int ch : model.nodes[pni].children)
            if (ch >= 0 && ch < (int)nN) animParent[ch] = (int)pni;
    std::vector<GQ> animRestLocal(nN, GQ{0,0,0,1}), animWorldRest(nN, GQ{0,0,0,1});
    for (size_t ni = 0; ni < nN; ni++) {
        float t3[3], q4[4], s3[3]; _gNodeRestTRS(model.nodes[ni], t3, q4, s3);
        animRestLocal[ni] = _qnorm(GQ{ q4[0], q4[1], q4[2], q4[3] });
    }
    auto worldOf = [&](std::vector<GQ>& local, std::vector<GQ>& world, std::vector<char>& done, int ni, auto&& self) -> GQ {
        if (done[ni]) return world[ni];
        GQ pw = { 0, 0, 0, 1 };
        int par = animParent[ni];
        if (par >= 0) pw = self(local, world, done, par, self);
        world[ni] = _qmul(pw, local[ni]); done[ni] = 1;
        return world[ni];
    };
    {
        std::vector<char> done(nN, 0);
        for (size_t ni = 0; ni < nN; ni++) worldOf(animRestLocal, animWorldRest, done, (int)ni, worldOf);
    }
    // Target skeleton: rest world rotations (P = non-bone ancestors of its root).
    GQ Pt = { sk->rootAncRot[0], sk->rootAncRot[1], sk->rootAncRot[2], sk->rootAncRot[3] };
    if (Pt.x == 0 && Pt.y == 0 && Pt.z == 0 && Pt.w == 0) Pt = { 0, 0, 0, 1 };
    Pt = _qnorm(Pt);
    std::vector<GQ> tgtRestLocal(sk->boneCount), tgtWorldRest(sk->boneCount);
    for (int bi = 0; bi < sk->boneCount; bi++) {
        const Anim3D::Quat& r = sk->bones[bi].restR;
        tgtRestLocal[bi] = _qnorm(GQ{ r.x, r.y, r.z, r.w });
        int par = sk->bones[bi].parentIdx;
        GQ pw = (par >= 0 && par < bi) ? tgtWorldRest[par] : Pt;
        tgtWorldRest[bi] = _qmul(pw, tgtRestLocal[bi]);
    }
    // How different are the two rest poses? (diagnostic)
    {
        float worst = 0.f; int diff = 0;
        for (int bi = 0; bi < sk->boneCount; bi++) {
            int ni = animJointNode[bi]; if (ni < 0) continue;
            float d = fabsf(animWorldRest[ni].x*tgtWorldRest[bi].x + animWorldRest[ni].y*tgtWorldRest[bi].y +
                            animWorldRest[ni].z*tgtWorldRest[bi].z + animWorldRest[ni].w*tgtWorldRest[bi].w);
            if (d > 1.f) d = 1.f;
            float deg = 2.f * acosf(d) * 57.29578f;
            if (deg > 2.f) diff++;
            if (deg > worst) worst = deg;
        }
        if (diff > 0 && !retargetRot)
            LOGW("[AnimLoad] '%s': %d bones have a different rest orientation (max %.1f deg) but rotation=local copies them as-is",
                 animFile, diff, worst);
    }
    // Root translation is expressed in the animation file's world frame: rotate it
    // into this skeleton's frame (identity when both files agree).
    GQ rootFrame = { 0, 0, 0, 1 };
    for (int bi = 0; bi < sk->boneCount; bi++) {
        if (sk->bones[bi].parentIdx >= 0 || animJointNode[bi] < 0) continue;
        int pn = animParent[animJointNode[bi]];
        GQ Aa = (pn >= 0) ? animWorldRest[pn] : GQ{ 0, 0, 0, 1 };
        rootFrame = _qmul(_qconj(Pt), Aa);
        break;
    }

    // ── Bake clips into the target Animator ──────────────────────────────────
    const float FPS = 30.f;
    int added = 0;

    for (const tinygltf::Animation& tgAnim : model.animations) {
        if (an->clipCount >= Anim3D::MAX_CLIPS) break;
        // data-driven loading (assets/Rigs/*.toml): only the requested clip of the file
        if (onlySource && onlySource[0] && tgAnim.name != onlySource) continue;

        // Compute total duration
        float maxT = 0.f;
        for (const auto& smp : tgAnim.samplers) {
            int ia = smp.input;
            if (ia < 0 || ia >= (int)model.accessors.size()) continue;
            const auto& ac = model.accessors[ia];
            const auto& bv = model.bufferViews[ac.bufferView];
            const float* times = (const float*)(
                model.buffers[bv.buffer].data.data() + bv.byteOffset + ac.byteOffset);
            for (int k = 0; k < (int)ac.count; k++)
                if (times[k] > maxT) maxT = times[k];
        }
        int fc = (int)(maxT * FPS) + 2;
        if (fc > Anim3D::MAX_KEYFRAMES) fc = Anim3D::MAX_KEYFRAMES;
        if (fc < 1) continue;

        Anim3D::AnimClip& clip = an->clips[an->clipCount];
        memset(&clip, 0, sizeof(clip));
        strncpy(clip.name, tgAnim.name.empty() ? "Anim" : tgAnim.name.c_str(), 63);
        clip.fps        = FPS;
        clip.frameCount = fc;
        clip.loop       = true;
        clip.boneCount  = sk->boneCount;
        if (!clip.allocKeys()) {
            LOGE("[AnimLoad] allocKeys FAILED clip='%s'", clip.name);
            continue;
        }

        int diagTransBones = 0, diagScaleBones = 0;
        std::vector<int> nodeChR(nN, -1);
        for (int ci = 0; ci < (int)tgAnim.channels.size(); ci++) {
            const auto& c_ = tgAnim.channels[ci];
            if (c_.target_path == "rotation" && c_.target_node >= 0 && c_.target_node < (int)nN) nodeChR[c_.target_node] = ci;
        }
        auto sampleQuatAt = [&](int ci, float tq, GQ& out) {
            const auto& ch  = tgAnim.channels[ci];
            const auto& smp = tgAnim.samplers[ch.sampler];
            int ia = smp.input, oa = smp.output;
            if (ia < 0 || oa < 0) return;
            int cnt = (int)model.accessors[ia].count; if (cnt <= 0) return;
            int f0 = cnt-1, f1 = cnt-1;
            for (int k = 0; k < cnt; k++) { float tt = _accF(model, ia, k, 0); if (tt <= tq) f0 = k; if (tt > tq) { f1 = k; break; } }
            float t0 = _accF(model, ia, f0, 0), t1 = _accF(model, ia, f1, 0);
            float frac = (t1 > t0) ? (tq - t0)/(t1 - t0) : 0.f; frac = frac < 0.f ? 0.f : (frac > 1.f ? 1.f : frac);
            GQ a = { _accF(model, oa, f0, 0), _accF(model, oa, f0, 1), _accF(model, oa, f0, 2), _accF(model, oa, f0, 3) };
            GQ b = { _accF(model, oa, f1, 0), _accF(model, oa, f1, 1), _accF(model, oa, f1, 2), _accF(model, oa, f1, 3) };
            if (a.x*b.x + a.y*b.y + a.z*b.z + a.w*b.w < 0.f) b = { -b.x, -b.y, -b.z, -b.w };
            out = _qnorm(GQ{ a.x + (b.x-a.x)*frac, a.y + (b.y-a.y)*frac, a.z + (b.z-a.z)*frac, a.w + (b.w-a.w)*frac });
        };
        std::vector<GQ> nodeLocalNow(nN), nodeWorldNow(nN), retq(sk->boneCount), wtNow(sk->boneCount);
        std::vector<char> nodeDone(nN);
        // For each frame, sample each bone channel
        for (int fi = 0; fi < fc; fi++) {
            float t_ = (float)fi / FPS;
            if (retargetRot) {
                // (1) this file's node world rotations at time t_
                for (size_t ni = 0; ni < nN; ni++) {
                    nodeLocalNow[ni] = animRestLocal[ni];
                    if (nodeChR[ni] >= 0) sampleQuatAt(nodeChR[ni], t_, nodeLocalNow[ni]);
                    nodeDone[ni] = 0;
                }
                for (size_t ni = 0; ni < nN; ni++) worldOf(nodeLocalNow, nodeWorldNow, nodeDone, (int)ni, worldOf);
                // (2) world-space motion delta, re-applied onto THIS skeleton's rest pose
                for (int bi = 0; bi < sk->boneCount; bi++) {
                    int par = sk->bones[bi].parentIdx;
                    GQ pw = (par >= 0 && par < bi) ? wtNow[par] : Pt;
                    int ni = animJointNode[bi];
                    if (ni < 0) { retq[bi] = tgtRestLocal[bi]; wtNow[bi] = _qmul(pw, retq[bi]); continue; }
                    GQ delta = _qmul(nodeWorldNow[ni], _qconj(animWorldRest[ni]));
                    wtNow[bi] = _qnorm(_qmul(delta, tgtWorldRest[bi]));
                    retq[bi]  = _qnorm(_qmul(_qconj(pw), wtNow[bi]));
                }
            }

            for (int bi = 0; bi < sk->boneCount; bi++) {
                // NOTE: AnimClip::kf(bone, frame) is keys[bone*frameCount + frame] (bone-major).
                // This loader used to write keys[frame*boneCount + bone] — a different layout —
                // so every keyframe of an animation-only file landed on the wrong bone/frame and
                // the pose was garbage (long spikes, the body lying flat). The character's own
                // clip is baked through kf() and was never affected.
                Anim3D::Keyframe& kf = clip.kf(bi, fi);
                kf.t = sk->bones[bi].restT;
                kf.r = sk->bones[bi].restR;
                kf.s = sk->bones[bi].restS;

                int targetNode = animJointNode[bi];
                if (targetNode < 0) continue;  // bone not in this anim file

                // Find channel indices for this node
                int chT=-1, chR=-1, chS=-1;
                for (int ci = 0; ci < (int)tgAnim.channels.size(); ci++) {
                    if (tgAnim.channels[ci].target_node == targetNode) {
                        const std::string& path = tgAnim.channels[ci].target_path;
                        if (path=="translation") chT=ci;
                        else if (path=="rotation")    chR=ci;
                        else if (path=="scale")       chS=ci;
                    }
                }

                auto sample = [&](int ci, int nC, float* out) {
                    if (ci < 0) return;
                    const auto& ch  = tgAnim.channels[ci];
                    const auto& smp = tgAnim.samplers[ch.sampler];
                    int ia = smp.input, oa = smp.output;
                    if (ia < 0 || oa < 0) return;
                    int cnt = (int)model.accessors[ia].count;
                    if (cnt <= 0) return;
                    int f0 = cnt-1, f1 = cnt-1;
                    for (int k=0; k<cnt; k++) {
                        float tt = _accF(model, ia, k, 0);
                        if (tt <= t_) f0=k;
                        if (tt >  t_) { f1=k; break; }
                    }
                    float t0 = _accF(model, ia, f0, 0);
                    float t1 = _accF(model, ia, f1, 0);
                    float frac = (t1 > t0) ? (t_ - t0)/(t1 - t0) : 0.f;
                    frac = frac < 0.f ? 0.f : (frac > 1.f ? 1.f : frac);
                    float sgn = 1.f;
                    if (nC == 4) {                       // quaternion: shortest arc
                        float d = 0.f;
                        for (int k=0; k<4; k++) d += _accF(model, oa, f0, k) * _accF(model, oa, f1, k);
                        if (d < 0.f) sgn = -1.f;
                    }
                    for (int k=0; k<nC; k++) {
                        float va = _accF(model, oa, f0, k);
                        float vb = _accF(model, oa, f1, k) * sgn;
                        out[k] = va + (vb-va)*frac;
                    }
                };

                const bool isRootBone = (sk->bones[bi].parentIdx < 0);
                float tv[3] = { kf.t.x, kf.t.y, kf.t.z };
                if (transMode == 1 || (transMode == 0 && isRootBone)) {
                    sample(chT, 3, tv);
                    float sc = isRootBone ? rootScale : transScale;
                    if (chT >= 0 && sc != 1.f) { tv[0] *= sc; tv[1] *= sc; tv[2] *= sc; }
                    if (chT >= 0 && isRootBone && retargetRot) { float o3[3]; _qrot(rootFrame, tv, o3); tv[0] = o3[0]; tv[1] = o3[1]; tv[2] = o3[2]; }
                    // diagnostics (frame 0): how far do this file's translations differ from the rest pose?
                    if (fi == 0 && chT >= 0 && !isRootBone) {
                        const Anim3D::Vec3& rt = sk->bones[bi].restT;
                        double lr = sqrt((double)rt.x*rt.x + (double)rt.y*rt.y + (double)rt.z*rt.z);
                        double dl = sqrt((double)(tv[0]-rt.x)*(tv[0]-rt.x) + (double)(tv[1]-rt.y)*(tv[1]-rt.y) + (double)(tv[2]-rt.z)*(tv[2]-rt.z));
                        if (lr > 1e-6 && dl / lr > 0.05) diagTransBones++;
                    }
                }   // else: keep THIS skeleton's own bone length (rest translation)
                kf.t = { tv[0], tv[1], tv[2] };

                float rv[4] = { kf.r.x, kf.r.y, kf.r.z, kf.r.w };
                if (retargetRot) { rv[0] = retq[bi].x; rv[1] = retq[bi].y; rv[2] = retq[bi].z; rv[3] = retq[bi].w; }
                else             sample(chR, 4, rv);
                float ql = sqrtf(rv[0]*rv[0]+rv[1]*rv[1]+rv[2]*rv[2]+rv[3]*rv[3]);
                if (ql > 1e-6f) { rv[0]/=ql; rv[1]/=ql; rv[2]/=ql; rv[3]/=ql; }
                if (fi > 0) {                            // same hemisphere as the previous frame
                    const Anim3D::Quat& pq = clip.kf(bi, fi - 1).r;
                    if (pq.x*rv[0] + pq.y*rv[1] + pq.z*rv[2] + pq.w*rv[3] < 0.f) { rv[0]=-rv[0]; rv[1]=-rv[1]; rv[2]=-rv[2]; rv[3]=-rv[3]; }
                }
                kf.r = { rv[0], rv[1], rv[2], rv[3] };

                float sv2[3] = { kf.s.x, kf.s.y, kf.s.z };
                if (useScale) sample(chS, 3, sv2);
                else if (fi == 0 && chS >= 0) {                    // diagnostics only
                    float probe[3] = { 1, 1, 1 }; sample(chS, 3, probe);
                    float dev = fmaxf(fabsf(probe[0]-sv2[0]), fmaxf(fabsf(probe[1]-sv2[1]), fabsf(probe[2]-sv2[2])));
                    if (dev > 0.05f) diagScaleBones++;
                }
                kf.s = { sv2[0], sv2[1], sv2[2] };
            }
        }

        if (newName && newName[0]) { strncpy(clip.name, newName, 63); clip.name[63] = '\0'; }
        if (loopMode >= 0)         clip.loop = (loopMode != 0);
        if (speed > 0.f && speed != 1.f) clip.fps = FPS * speed;
        an->clipCount++;
        added++;
        LOGI("[AnimLoad] '%s' -> clip '%s' (%d frames, %.2fs, %d/%d bones matched)",
             animFile, clip.name, fc, maxT, matched, sk->boneCount);
        (void)diagTransBones; (void)diagScaleBones;
    }

    if (added == 0 && onlySource && onlySource[0]) {
        // The clip name in the rig file ("source") didn't match anything in the file:
        // say what IS in there so the entry can be fixed (or set "source": "" for the first clip).
        std::string names;
        for (const tinygltf::Animation& a2 : model.animations) names += "'" + a2.name + "' ";
        LOGE("[AnimLoad] '%s': no animation named '%s'. The file contains: %s", animFile, onlySource,
             names.empty() ? "(no animations)" : names.c_str());
    }
    if (added > 0 && an->curClip < 0)
        Anim3D::play(an, an->clips[0].name);

    return added;
}
