// =============================================================================
// world/WorldAssets.cpp  -  init, skybox, GLTF / OBJ mesh loading, static batching, viewport resize
// (split out of the old world/*.cpp; shared state: WorldInternal.h, public API: World.h)
// =============================================================================
#include "world/WorldInternal.h"

namespace TDWorld {
// =============================================================================
// =============================================================================
// init  — delegates all GPU work to API_init()
// =============================================================================
void init(AAssetManager* mgr)
{
    gSkinWidth = gSettings.physics.skinWidth > 0.002f ? gSettings.physics.skinWidth : 0.03f;   // engine_config.toml player.skinWidth
    API_init(mgr, 1, 1);
    GetFixedUpdateAccumulator().Reset();
    LOGI("TDWorld init complete");
}

// =============================================================================
// Skybox  — sphere skydome via API_setSkybox(equirectPng)
// =============================================================================
void setSkybox(const char* /*r*/, const char* /*l*/,
               const char* /*t*/, const char* /*b*/,
               const char* /*f*/, const char* /*bk*/)
{
    LOGI("setSkybox(6-face): use API_setSkybox(equirectPng) for sphere skydome.");
}

// =============================================================================
// GLTF  — delegate to API_loadGLTFMesh()
// =============================================================================
// FIX: Walking.gltf lives at "Animation/Walking.gltf".
// Its internal buffer URI is "Walking.bin" — relative to "Animation/", NOT
// to the asset root.  We set the base directory in the loader before calling
// API_loadGLTFMesh() so it resolves the .bin correctly.
// =============================================================================
bool loadGLTF(Node3D* n, const char* file)
{
    if (!n) return false;

    // Extract directory prefix from file path so the loader can resolve
    // relative buffer URIs (e.g. "Walking.bin" → "Animation/Walking.bin").
    char baseDir[256] = "";
    const char* lastSlash = strrchr(file, '/');
    if (lastSlash) {
        size_t len = (size_t)(lastSlash - file) + 1;   // keep trailing /
        if (len < sizeof(baseDir)) {
            memcpy(baseDir, file, len);
            baseDir[len] = '\0';
        }
    }
    // Tell the GLTF loader which directory to prepend for buffer URIs.
    // API_setGLTFBaseDir() must be implemented in loaders/GltfLoader.h (see comment below).
    API_setGLTFBaseDir(baseDir);

    int idx = API_loadGLTFMesh(file);

    // Reset base dir so subsequent loads from the asset root aren't affected.
    API_setGLTFBaseDir("");

    if (idx < 0) {
        LOGE("loadGLTF failed '%s' baseDir='%s' isPlayer=%d",
             file, baseDir, (int)isLocalPlayer(n));
        must<Mesh3D>(n).meshIdx = -1;
        // gPlayerNode stays NULL — camera orbit will be broken.
        // Fall back: still mark the node as player so gameplay can continue.
        if (isLocalPlayer(n)) {
            gPlayerNode = n;
        }
        return false;
    }


    must<Mesh3D>(n).meshIdx = idx;
    // Size, HP and team come from the data that spawned the character (game.data participants / the scene file); a
    // Character3D is not solid by default (nodes/Nodes.h), so nothing role-specific is applied here any more.
    if (isLocalPlayer(n)) gPlayerNode = n;
    // Give this node its own independent animation state if the mesh is
    // skinned — see the Node3D::animator comment in world/World.h. GLTF is the
    // format actually used for rigged/animated characters in this engine,
    // so this is the important call site for player/enemy models.
    API_initNodeAnimation(n);
    // Static geometry changed — invalidate tri cache
    InvalidateWorldTriCache();
    return true;
}

// =============================================================================
// Static batching  — delegate to API_bakeBatch / API_clearBatch
// =============================================================================
void bakeBatch()  { API_bakeBatch(gNodes, gNodeCount); }
void clearBatch() { API_clearBatch(); }

void resize(int w, int h) { gW=w; gH=h; }

}  // namespace TDWorld

namespace TDWorld {
bool loadMesh(Node3D* n, const char* objFile) {
    if (!n) return false;
    // Cache check
    for (int i=0;i<gMeshCount;i++)
        if (!strcmp(gMeshes[i].file,objFile)) { must<Mesh3D>(n).meshIdx = i; goto post_load; }
    {
        int idx=API_loadOBJMesh(objFile);
        if (idx<0) return false;
        must<Mesh3D>(n).meshIdx = idx;
    }
post_load:
    // Size, HP and team come from the data that spawned the character (game.data participants / the scene file); a
    // Character3D is not solid by default (nodes/Nodes.h), so nothing role-specific is applied here any more.
    if (isLocalPlayer(n)) gPlayerNode = n;
    // Give this node its own independent animation state if the mesh is
    // skinned — see the Node3D::animator comment in world/World.h. No-op for
    // static (non-skinned) meshes, and safe to call again if loadMesh() is
    // ever re-run for this node (e.g. a model swap).
    API_initNodeAnimation(n);
    // InitState is called by loadScene flushNode() for scene-loaded nodes.
    // For runtime-created nodes, caller must call must<Collision3D>(node).body.InitState() explicitly.
    return true;
}

bool loadCube(Node3D* n, float r, float g, float b) {
    Mesh3D* m = as<Mesh3D>(n);
    if (!m) return false;
    const int idx = API_createCubeMesh(r, g, b);
    if (idx < 0) return false;
    m->meshIdx = idx;
    return true;
}

bool loadQuad(Node3D* n, float r, float g, float b, float width, float depth) {
    Mesh3D* m = as<Mesh3D>(n);
    if (!m) return false;
    const int idx = API_createQuadMesh(r, g, b, width, depth);
    if (idx < 0) return false;
    m->meshIdx = idx;
    return true;
}

bool loadCapsule(Node3D* n, float r, float g, float b) {
    Mesh3D* m = as<Mesh3D>(n);
    if (!m) return false;
    const int idx = API_createCapsuleMesh(r, g, b);
    if (idx < 0) return false;
    m->meshIdx = idx;
    return true;
}

}  // namespace TDWorld

