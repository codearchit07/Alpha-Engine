// =============================================================================
// render/GltfMeshLoader.cpp  -  GLTF 2.0 / GLB loading: geometry, skeleton, animation clips
// (split out of the old render/*.cpp; shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
#include "render/RenderInternal.h"


// =============================================================================
// GLTF 2.0 / GLB loader  — geometry + skeletal skinning + animations
// FIX: GLTF .bin URI resolution
// Root cause of invisible player:
//   Walking.gltf is at "Animation/Walking.gltf"; its buffer URI is "Walking.bin".
//   Old open: AAssetManager_open(mgr,"Walking.bin")         <- NOT FOUND
//   New open: AAssetManager_open(mgr,"Animation/Walking.bin") <- FOUND
//
// world/*.cpp::loadGLTF sets API_setGLTFBaseDir("Animation/") before calling
// API_loadGLTFMesh(), then resets to "" after.
// In loaders/GltfLoader.h replace every buffer URI open with API_resolveGLTFUri().
// =============================================================================
static char g_gltfBaseDir[256] = "";

void API_setGLTFBaseDir(const char* dir) {
    if (!dir || !dir[0]) { g_gltfBaseDir[0] = '\0'; return; }
    strncpy(g_gltfBaseDir, dir, sizeof(g_gltfBaseDir) - 1);
    g_gltfBaseDir[sizeof(g_gltfBaseDir)-1] = '\0';
    // Ensure trailing slash
    size_t len = strlen(g_gltfBaseDir);
    if (len > 0 && g_gltfBaseDir[len-1] != '/' && len+1 < sizeof(g_gltfBaseDir)) {
        g_gltfBaseDir[len]   = '/';
        g_gltfBaseDir[len+1] = '\0';
    }

}

// Resolve a GLTF buffer URI relative to the current base directory.
// Usage inside loaders/GltfLoader.h:
//   char rBuf[512];
//   const char* rUri = API_resolveGLTFUri(rawUri, rBuf, sizeof(rBuf));
//   AAsset* a = AAssetManager_open(gAPIMgr, rUri, AASSET_MODE_BUFFER);
const char* API_resolveGLTFUri(const char* uri, char* outBuf, int outBufSz) {
    if (!uri || !uri[0] || uri[0]=='/' || strstr(uri,"://") || g_gltfBaseDir[0]=='\0')
        return uri;
    snprintf(outBuf, (size_t)outBufSz, "%s%s", g_gltfBaseDir, uri);
    return outBuf;
}

// ── tinygltf implementation (compiled exactly once, here) ─────────────────────
// TextureCache.cpp already owns STB_IMAGE_IMPLEMENTATION for the project.
// Tell tinygltf not to compile stb_image or stb_image_write again.
#define TINYGLTF_IMPLEMENTATION
#define TINYGLTF_NO_INCLUDE_STB_IMAGE        // owned by TextureCache.cpp
#define TINYGLTF_NO_INCLUDE_STB_IMAGE_WRITE  // we never write images
#include "loaders/GltfLoader.h"

int API_loadGLTFMesh(const char* file) {
    g_gltfMaxTexSize = gSettings.render.maxTextureSize > 64 ? gSettings.render.maxTextureSize : 1024;   // texture LOD (engine_config.toml render.maxTextureSize)
    if(gMeshCount>=MAX_MESHES){ LOGE("MAX_MESHES"); return -1; }
    for(int i=0;i<gMeshCount;i++) if(!strcmp(gMeshes[i].file,file)) return i;
    int idx = loadGLTFIntoMesh(file);
    if(idx<0) LOGE("[GLTF] FAILED '%s' — check .bin exists at '%s*.bin'",
                   file, g_gltfBaseDir);
    return idx;
}

// Nodes that own a per-instance Animator copy. A clip loaded onto the MESH after
// a node was created (skin first, animations later) is copied into these too.

static int _loadAnimAndPropagate(const char* animFile, int targetMeshIdx, const char* source,
                                 const char* newName, float speed, int loopMode,
                                 int transMode, bool useScale, int rotMode) {
    int before = (targetMeshIdx >= 0 && targetMeshIdx < gMeshCount && gMeshes[targetMeshIdx].animator)
                 ? gMeshes[targetMeshIdx].animator->clipCount : 0;
    int added = _loadGLTFAnimImpl(animFile, targetMeshIdx, source, newName, speed, loopMode, transMode, useScale, rotMode);
    if (added > 0) {
        // Push the new clips into every per-node animator of this mesh (they were
        // memcpy'd from the mesh animator when the node was created, so they
        // wouldn't otherwise know about clips loaded afterwards). Keyframe
        // buffers are shared, read-only.
        Anim3D::Animator* ma = gMeshes[targetMeshIdx].animator;
        for (int i = 0; i < gAnimNodeCount; i++) {
            Node3D* nd = gAnimNodes[i];
            if (!nd) continue;
            Anim3D::Animator* ndAnim = animatorOf(nd);
            if (!ndAnim || meshIndexOf(nd) != targetMeshIdx) continue;
            for (int c = before; c < ma->clipCount && ndAnim->clipCount < Anim3D::MAX_CLIPS; c++)
                ndAnim->clips[ndAnim->clipCount++] = ma->clips[c];
        }
    }
    return added;
}

int API_loadGLTFAnim(const char* animFile, int targetMeshIdx) {
    return _loadAnimAndPropagate(animFile, targetMeshIdx, nullptr, nullptr, 1.f, -1, 0, false, 0);
}
int API_loadGLTFAnimNamed(const char* animFile, int targetMeshIdx,
                          const char* source, const char* newName, float speed, int loopMode,
                          int transMode, bool useScale, int rotMode) {
    return _loadAnimAndPropagate(animFile, targetMeshIdx, source, newName, speed, loopMode, transMode, useScale, rotMode);
}

Anim3D::Animator* API_getMeshAnimator(int idx) {
    if(idx<0||idx>=gMeshCount) return nullptr;
    return gMeshes[idx].animator;
}

