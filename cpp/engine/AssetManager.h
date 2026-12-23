#pragma once
#include "render/TextureCache.h"
#include "render/ShaderCache.h"
#include "../core/FontCache.h"
#include <android/asset_manager.h>
#include <string>
#include <cstddef>

// ── AssetManager ──────────────────────────────────────────────────────────────
// Single entry point for all asset types.
//
// Architecture:
//   AssetManager
//    ├─ TextureCache   — PNG/JPEG → GL textures
//    ├─ ShaderCache    — GLSL → compiled GLuint programs
//    ├─ FontCache      — TTF → FreeType atlas textures  (existing)
//    └─ (MeshCache)    — reserved for 3D geometry
//
// All sub-caches use:
//   • lazy loading (first access triggers load)
//   • reference counting (prevent duplicate loads)
//   • caching (subsequent requests return existing entry)
//   • memory tracking (totalMemoryBytes())
//
// Usage:
//   GLuint bg = AssetManager::getTexture("ui/menu_bg.png");
//   ShaderProgram* s = AssetManager::getShader(myVert, myFrag);
//   Font* f = AssetManager::getFont(24);
// ─────────────────────────────────────────────────────────────────────────────

class AssetManager {
public:
    // ── Setup ─────────────────────────────────────────────────────
    static void setNativeAssetManager(AAssetManager* mgr) { nativeMgr = mgr; }
    static AAssetManager* getNative() { return nativeMgr; }

    // ── Texture ───────────────────────────────────────────────────
    // Returns GL texture id (0 on failure).
    // Path is relative to APK assets/ folder: "ui/button.png"
    static GLuint getTexture(const char* path);



    // ── Shader ────────────────────────────────────────────────────
    // Returns compiled program (nullptr on error).
    // Shader is compiled once; all subsequent calls return the same object.
    static ShaderProgram* getShader(const char* vertSrc, const char* fragSrc);
    static ShaderProgram* getShaderByKey(const std::string& key,
                                         const char* vertSrc, const char* fragSrc);

    // ── Font ──────────────────────────────────────────────────────
    static Font* getFont(int sp)  { return FONTS.atSp(sp); }
    static Font* getBodyFont()    { return FONTS.body(); }
    static Font* getTitleFont()   { return FONTS.title(); }

    // ── Raw asset bytes ───────────────────────────────────────────
    // Read any file from APK assets into a vector<uint8>.
    // Caller owns the buffer — call AAsset_close yourself if using raw AAsset.
    static bool readBytes(const char* path,
                          std::vector<unsigned char>& out);



    // ── Stats ─────────────────────────────────────────────────────
    static size_t totalMemoryBytes();
    static void   logStats();

private:
    static AAssetManager* nativeMgr;
};
