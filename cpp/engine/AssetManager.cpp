#include "AssetManager.h"
#include "io/FileSystem.h"
#include <android/log.h>

#define TAG "AssetManager"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

AAssetManager* AssetManager::nativeMgr = nullptr;

// ── Texture ───────────────────────────────────────────────────────────────────
GLuint AssetManager::getTexture(const char* path) {
    if(!nativeMgr) { LOGE("AAssetManager not set"); return 0; }
    TextureEntry* e = TEXTURES.load(path, nativeMgr);
    return e ? e->id : 0;
}



// ── Shader ────────────────────────────────────────────────────────────────────
ShaderProgram* AssetManager::getShader(const char* vertSrc, const char* fragSrc) {
    return SHADERS.getShader(vertSrc, fragSrc);
}

ShaderProgram* AssetManager::getShaderByKey(const std::string& key,
                                             const char* vertSrc,
                                             const char* fragSrc) {
    return SHADERS.getShaderByKey(key, vertSrc, fragSrc);
}

// ── Raw bytes ─────────────────────────────────────────────────────────────────
bool AssetManager::readBytes(const char* path, std::vector<unsigned char>& out) {
    AAsset* a = FileSystem::openAsset(path);
    if(!a) { LOGE("Asset not found: %s", path); return false; }
    size_t sz = AAsset_getLength(a);
    out.resize(sz);
    AAsset_read(a, out.data(), sz);
    AAsset_close(a);
    return true;
}



// ── Stats ─────────────────────────────────────────────────────────────────────
size_t AssetManager::totalMemoryBytes() {
    return TEXTURES.totalMemoryBytes();
}

void AssetManager::logStats() {
    size_t mb = totalMemoryBytes();
    LOGI("AssetManager stats:");
    LOGI("  Textures:  %d  (%.2f MB GPU)", TEXTURES.count(),
         (float)mb / (1024.f * 1024.f));
    LOGI("  Shaders:   %d  (compiled)",    SHADERS.count());
}
