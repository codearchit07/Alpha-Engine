// =============================================================================
// render/TextureLoader.cpp  -  API_loadTexture: image file -> GL texture
// (split out of the old render/*.cpp; shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
#include "render/RenderInternal.h"

// =============================================================================
// =============================================================================
// Texture loader
// =============================================================================
GLuint API_createTextureRGBA(const unsigned char* rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0) return 0;
    GLuint t = 0;
    glGenTextures(1, &t);
    if (!t) return 0;
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return t;
}

GLuint API_loadTexture(const char* rawPath) {
    // Strip any directory prefix — APK assets are stored flat.
    const char* name = rawPath;
    for (const char* p = rawPath; *p; p++)
        if (*p == '/' || *p == '\\') name = p + 1;

    // Route through TextureCache:
    //   First call  → disk miss  → decode PNG from APK → write .img to disk
    //   Later calls → disk hit   → load .img binary (no APK open, no stbi)
    //   Same session → RAM hit   → return instantly
    TextureEntry* e = TEXTURES.load(name, gAPIMgr);
    if (!e) { LOGE("Tex failed: '%s'", name); return 0; }
    LOGI("Tex '%s' %dx%d id=%u", name, e->width, e->height, e->id);
    return e->id;
}

