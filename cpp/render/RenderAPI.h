#pragma once
#include <vector>
// =============================================================================
// render/RenderAPI.h  —  TDWorld Asset & Rendering API
// =============================================================================
// All mesh loading (OBJ, GLTF), texture loading, GPU resource management,
// skydome, static batching, skinning, and render draw-calls live in render/*.cpp.
//
// world/*.cpp includes this header and delegates init/render/destroy to it.
// Scripts include this header only if they need loadTexture or animation access.
//
// USAGE
// ─────
//   // Init (called from TDWorld::init after GL context is live):
//   API_init(mgr, screenW, screenH);
//
//   // Load an OBJ mesh into a Node3D:
//   int mi = API_loadOBJMesh("soldier.obj");
//   must<Mesh3D>(node).meshIdx = mi;   // was: node->_meshIdx = mi; — see nodes/Nodes.h
//
//   // Load a GLTF/GLB (bones + animations loaded automatically):
//   int mi = API_loadGLTFMesh("soldier.glb");
//   must<Mesh3D>(node).meshIdx = mi;
//   // Obtain the animator to control playback:
//   Anim3D::Animator* anim = API_getMeshAnimator(mi);
//   if (anim) Anim3D::play(anim, "Walk");
//
//   // Each frame, advance skinning before calling render():
//   for (int i = 0; i < nodeCount; i++)
//       API_updateMeshSkinning(node[i]._meshIdx, dt);
//
//   // Sphere skydome (equirectangular PNG):
//   API_setSkybox("sky_equirect.png");
//
//   // Static batching (call once after scene load, before first render):
//   API_bakeBatch(nodes, nodeCount);
// =============================================================================

#include <android/asset_manager.h>
#include <GLES2/gl2.h>
#include "animation/Animation3D.h"
#include "math/Geometry.h"   // for TDWorld::ColTri

// Forward declarations
struct Node3D;

// =============================================================================
// GPU types  (shared between render/*.cpp and world/*.cpp's render loop)
// =============================================================================
struct GPUVert { float x,y,z, nx,ny,nz, u,v; };

namespace TDWorld { struct ColTri; }

struct MatSlot {
    char   name[64];      // material name (e.g. "Soldier", "Material.001")
    char   texFile[128];  // texture asset path used as AssetCache key (bare or subdir)
    GLuint tex;           // GL texture id (session-only)
    float  alphaCut;      // alpha-test threshold; 0 = engine default (0.01). glTF alphaMode MASK/BLEND (hair, lashes, cloth)
    bool   doubleSided;   // draw without back-face culling (glTF doubleSided)
};
struct MeshPart { int start, count, mat; };

#define MAX_MESH_PARTS 64
#define MAX_MESH_MATS  32
#define MAX_MESHES     96   // one slot per distinct model file (the level kit alone is ~55); a Mesh is ~6 KB
#define MAX_NODES_BATCHED 512   // keep equal to MAX_NODES in world/*.cpp

struct Mesh {
    // ── GPU ────────────────────────────────────────────────────────────────────
    GLuint   vbo;           // static draw (bind-pose or non-skinned)
    GLuint   dynVBO;        // dynamic draw; used when skinned (0 = not skinned)
    GLuint   skinVBO;       // static: pos+norm+uv+joints+weights, 16 floats/vertex, for GPU skinning (0 = not built)
    GLuint   skinIBO;       // GL_UNSIGNED_SHORT indices into skinVBO (0 = skinVBO is a plain expanded triangle list)
    MeshPart parts[MAX_MESH_PARTS]; int partCount;
    MatSlot  mats [MAX_MESH_MATS];  int matCount;
    int      vertCount;
    char     file[128];

    // ── Collision geometry ─────────────────────────────────────────────────────
    TDWorld::ColTri* ctris; int triCount;

    // ── Bounds ─────────────────────────────────────────────────────────────────
    struct V3 { float x,y,z; } aabbMin, aabbMax;

    // ── CPU copies ─────────────────────────────────────────────────────────────
    GPUVert* cpuVerts;      // for static batching; freed after API_bakeBatch()

    // ── Skinning / Animation ───────────────────────────────────────────────────
    Anim3D::SkinVertex* skinVerts;   // bind-pose per-vertex bone weights (nullptr = no skin)
    int                  skinVertCount;
    float*               skinnedOut; // scratch: skinVertCount × 8 floats for applySkinning

    Anim3D::Skeleton*   skeleton;    // owned; nullptr = no skeleton
    Anim3D::Animator*   animator;    // owned; nullptr = no animation
};

// Global mesh registry (defined in render/*.cpp, extern'd for render loop)
extern Mesh          gMeshes[MAX_MESHES];
extern int           gMeshCount;
extern AAssetManager* gAPIMgr;

// ── Shader locations (needed by render loop in world/*.cpp) ───────────────────
extern GLint  API_loc_aPos, API_loc_aNorm, API_loc_aUV;
extern GLint  API_loc_uMVP, API_loc_uModel, API_loc_uTex, API_loc_uTint;
// Lighting uniforms — populated from world.lgt via API_setLighting()
extern GLint  API_loc_uSunDir;      // vec3  world-space sun direction (normalised)
extern GLint  API_loc_uSunColor;    // vec3  sun colour × intensity
extern GLint  API_loc_uAmbient;     // vec3  ambient sky colour
extern GLint  API_loc_uExposure;    // float HDR exposure (1.0 = linear)
extern GLint  API_loc_uFogColor;    // vec3  fog colour
extern GLint  API_loc_uFogDensity;  // float exponential fog density (0=off)
// Apply a full lighting state in one call (called by LightLoader)
void API_setLighting(float sunDirX,  float sunDirY,  float sunDirZ,
                     float sunR,     float sunG,     float sunB,
                     float ambR,     float ambG,     float ambB,
                     float exposure,
                     float fogR,     float fogG,     float fogB,
                     float fogDensity);
extern GLuint API_gProg;
extern GLuint API_gWhiteTex;


// ── Static batch table ────────────────────────────────────────────────────────
// One batch = the triangles of ONE texture inside ONE spatial cell (a "chunk"), so it can be frustum / distance culled.
// lodVbo (optional) is a vertex-clustered, cheaper copy drawn beyond engine_config.toml render.lodDistance.
struct StaticBatch {
    GLuint vbo; int vertCount; GLuint tex;
    float cx, cy, cz, radius;      // bounding sphere (world space)
    GLuint lodVbo; int lodVerts;
    bool   alpha;                  // the chunk's material is alpha-tested (leaves): drawn with the foliage shader variant, after the opaque chunks
    bool   shadowOnly;             // a coarse shadow caster of the instanced vegetation: drawn in the shadow pass only (render/Foliage.cpp)
    GLuint vao, lodVao;            // vertex array objects for vbo / lodVbo, created on first draw (render/VertexArrays.cpp); 0 = none
};
#define MAX_BATCHES 768
extern StaticBatch gBatches[MAX_BATCHES];
extern int         gBatchCount;
extern bool        gNodeBatched[MAX_NODES_BATCHED]; // index = gNodes[] index

// ── Instanced vegetation (render/Foliage.cpp) ─────────────────────────────────────────────────────────────────────────────────────────────
// API_bakeBatch offers every static node to Foliage_tryAdd; an accepted node is NOT baked into the chunks but drawn as an instance.
struct Node3D;
struct Mesh;
void Foliage_reset();                                                  // forget the registered instances (every bake attempt starts with it)
bool Foliage_tryAdd(Node3D* e, int meshIdx, const float* modelMatrix); // true: the node is an instance, do not bake it
void Foliage_finish();                                                 // after the bake: upload the simplified models and the shadow-only chunks
bool Foliage_isVegetation(const Mesh* m);                                  // vegetation model (alpha-tested material or a nature-kit name)
void API_markTextureOpaque(unsigned tex);                                 // the texture has no alpha channel (an ETC2 RGB8 upload): chunks that use only such textures draw without a discard
bool API_isTextureOpaque(unsigned tex);
void Foliage_clear();                                                  // free the GL objects (API_clearBatch)
int  Batch_buildLod(const struct GPUVert* in, int n, float cell, std::vector<struct GPUVert>& out);   // vertex-clustering LOD (StaticBatching.cpp)

// ── Frustum plane (shared) ────────────────────────────────────────────────────
struct FrustumPlane { float x,y,z,d; };
void API_drawFoliage(const float* VP, const FrustumPlane* frustum, float camX, float camY, float camZ);

// =============================================================================
// API functions
// =============================================================================

// ── Lifecycle ─────────────────────────────────────────────────────────────────
void API_init   (AAssetManager* mgr, int w, int h);
void API_unloadScene();   // free the scene's meshes / textures / batch / skybox, keep the renderer (scene switch)
void API_destroy();

// ── Texture loading ───────────────────────────────────────────────────────────
GLuint API_loadTexture(const char* assetName);
// A GL texture from RGBA pixels already in memory (straight alpha, w*h*4 bytes), linear filtered, clamped. 0 on failure. (UI style-file vectors)
GLuint API_createTextureRGBA(const unsigned char* rgba, int w, int h);

// ── OBJ mesh loading ──────────────────────────────────────────────────────────
// Returns mesh index (>= 0) or -1 on failure. Meshes are cached by filename.
int API_loadOBJMesh(const char* objFile);

// Built-in 1 x 1 x 1 m cube centred on the origin, one solid colour (r,g,b 0..1). Returns the mesh index or -1.
int API_createCubeMesh(float r, float g, float b);
// Built-in 2 m tall capsule (axis Y, radius 0.5 m) centred on the origin, one solid colour.
int API_createCapsuleMesh(float r, float g, float b);
int API_createQuadMesh(float r, float g, float b, float width, float depth);   // a flat w x d rectangle in the XZ plane, normal +Y (Quad3D)

// ── GLTF/GLB mesh loading ─────────────────────────────────────────────────────
// Loads geometry. If the file contains a skin and animations they are loaded
// automatically into Mesh::skeleton / Mesh::animator.
// Returns mesh index (>= 0) or -1 on failure.
// Set by the scene loader around a load: alpha:pivot="center" on <MeshInstance> -> the model's bounding-box centre is its origin.
inline bool gGltfPivotCenter = false;
int API_loadGLTFMesh(const char* gltfFile);

// Load animation clips from an animation-only GLTF/GLB ("Without Skin" export)
// and graft them onto an existing mesh's Animator.  The target mesh must have
// a Skeleton (loaded via API_loadGLTFMesh).  Bones are matched by NAME so the
// anim file's joint ordering does not need to match the base mesh.
//
//   int soldier = API_loadGLTFMesh("Soldier.glb");
//   API_loadGLTFAnim("Walking.gltf",  soldier);
//   API_loadGLTFAnim("Running.gltf",  soldier);
//   API_loadGLTFAnim("Jump.gltf",     soldier);
//
// Returns the number of clips added, or 0 on failure.
int API_loadGLTFAnim(const char* animFile, int targetMeshIdx);
// Same, but load only the clip called `source` (glTF animation name; "" = all clips),
// rename it to `newName`, and set its speed multiplier / loop flag (loopMode: -1 keep, 0 no, 1 yes).
int API_loadGLTFAnimNamed(const char* animFile, int targetMeshIdx,
                          const char* source, const char* newName, float speed, int loopMode,
                          int transMode = 0, bool useScale = false,    // transMode: 0 root only, 1 all, 2 none
                          int rotMode = 0);                              // rotMode: 0 world-space retarget, 1 local copy

// Set the base directory that the GLTF loader uses to resolve relative paths
// for .bin and image files.  Call before API_loadGLTFMesh / API_loadGLTFAnim,
// reset to "" after loading.  (Usually set to the folder containing the .gltf)
void API_setGLTFBaseDir(const char* dir);

// ── Animation access ──────────────────────────────────────────────────────────
// Returns the animator embedded in the mesh (nullptr if not animated).
// The animator is owned by the Mesh; do NOT free it manually.
Anim3D::Animator* API_getMeshAnimator(int meshIdx);

// Advance animation time and upload skinned vertices to dynVBO.
// Call each frame for every animated mesh before API_drawNode().
// dt = frame delta time (seconds).
void API_updateMeshSkinning(int meshIdx, float dt);

// ── Per-instance animation (independent playback per Node3D) ──────────────────
// See the Node3D::animator comment in world/World.h for why this exists: without
// it, every node sharing a skinned mesh file (e.g. all enemies using one
// rig) shares one Animator and renders the exact same pose.
//
// Call once after loadMesh() assigns the node's _meshIdx. No-op (and safe to
// call again) if the mesh isn't skinned, or the node already has its own
// animator. Copies the mesh's template Animator (shares the read-only
// skeleton + clip keyframe data, independent curClip/curTime/bone matrices)
// and allocates the node its own CPU skin-output buffer + GPU dynVBO.
void   API_initNodeAnimation  (Node3D* n);
void   API_ensureNodeAnimationGL(Node3D* n);   // GL thread only: creates the node's dynVBO (see MeshSkinning.cpp)

// Per-instance equivalent of API_updateMeshSkinning: advances THIS node's
// own animator by dt and re-skins into THIS node's own buffer/dynVBO. No-op
// if the node has no per-instance animator (e.g. static props).
//
// skinGeometry=false advances the animation clock + bone matrices only (cheap,
// ~65 bones) and skips the per-vertex CPU skinning pass and the GPU buffer
// upload (the expensive part, proportional to vertex count). The caller uses
// this for enemies that are off-screen or far away this frame.
void   API_updateNodeSkinning (Node3D* n, float dt, bool skinGeometry = true);

// Same sphere-vs-frustum test API_drawNode() performs, exposed so the render
// loop can decide BEFORE skinning whether a node will actually be drawn.
bool   API_isNodeVisible      (int meshIdx, float posX, float posY, float posZ,
                               float scaleX, float scaleY, float scaleZ,
                               const FrustumPlane* frustum);

// The VBO to actually bind when drawing this node: its own per-instance
// dynVBO if API_initNodeAnimation() gave it one, otherwise the shared mesh
// VBO — same fallback the old shared-dynVBO code path used.
GLuint API_getNodeDrawVBO     (const Node3D* n);

// ── Skydome (sphere / equirectangular) ───────────────────────────────────────
// equirectPng: asset name of a 2:1 equirectangular panorama image.
// The sphere is rendered as an inside-out unit sphere centred on the camera.
void API_setSkybox  (const char* equirectPng);
void API_clearSkybox();

// ── Static batching ───────────────────────────────────────────────────────────
// Merges all non-player, non-enemy, isRender nodes into per-texture VBOs.
// nodes: pointer to the engine's Node3D array.
// nodeCount: number of nodes.
// After this call, gNodeBatched[i] == true for merged nodes; render() skips them.
void API_bakeBatch (Node3D* const* nodes, int nodeCount);   // nodes[i] = the node pool (heap nodes)
void API_clearBatch();

// ── Frustum helpers ───────────────────────────────────────────────────────────
void API_extractFrustum  (const float* colMajorVP, FrustumPlane pl[6]);
bool API_sphereInFrustum (const FrustumPlane* pl,
                           float cx, float cy, float cz, float r);

// ── Render draw-call helpers ──────────────────────────────────────────────────
// All functions below must be called between API_beginDraw / API_endDraw.

// Call at start of render() after computing P and V matrices.
void API_beginDraw (const float* P_colMajor, const float* V_colMajor);

// ── Shadow pass — call BEFORE API_beginDraw each frame ────────────────────────
// 1. API_buildLightVP(sunDir, sceneRadius) — build orthographic light-space VP
// 2. API_beginShadowPass()                 — bind shadow FBO, clear depth
// 3. API_drawNodeShadow(meshIdx, x,y,z,ry) — depth-only draw per visible node
// 4. API_endShadowPass(screenW, screenH)   — restore main FBO, bind shadow tex
// 5. API_beginDraw(P, V)                   — normal scene pass
// 6. API_uploadLightVP()                   — upload gLightVP to scene shader
void API_buildLightVP(const float* sunDir3, float sceneRadius);
void API_setShadowCentre(float x, float y, float z);  // call before API_buildLightVP
void API_beginShadowPass();
// overrideVBO: draw this buffer instead of the mesh's shared one — pass the
// node's per-instance skinned buffer (API_getNodeDrawVBO) so an animated
// character casts the shadow of the pose it is actually in.
void API_drawNodeShadow(int meshIdx, float x, float y, float z, float ry,
                        float sx = 1.f, float sy = 1.f, float sz = 1.f,
                        GLuint overrideVBO = 0,
                        const float* gpuBones = nullptr, int gpuBoneVecs = 0);

// ── GPU skinning ─────────────────────────────────────────────────────────────
// Bones are uploaded as uniforms and blended in the vertex shader, so the CPU
// no longer skins every vertex or re-uploads a vertex buffer per character.
bool         API_gpuSkinAvailable();               // device + shaders support it
bool         API_gpuSkinActive();                  // available AND enabled
void         API_setGpuSkinEnabled(bool on);       // Debug panel switch
bool         API_gpuSkinEnabled();
// Packs this node's current bone matrices into 3 rows/bone (valid until the
// next call). Returns nullptr if the node has no animator.
const float* API_packNodeBones(const Node3D* n, int* outVecs);

// Debug: draw skinned characters in their BIND POSE (T-pose) instead of the
// animated pose. If a character looks right in this mode but wrong when
// animating, the mesh / textures / skinning weights are fine and the problem is
// in the skeleton or animation data. GPU skinning only.
void API_setBindPoseView(bool on);
bool API_bindPoseView();
void API_endShadowPass(int screenW, int screenH);
// Far shadow cascade (see engine_config.toml shadow.farRadius). Call after the near pass:
//   API_buildLightVPFar(sunDir); if (API_beginShadowPassFar()) { draw...; API_endShadowPassFar(w,h); }
// then API_setFarShadowActive(true) before the scene pass (false if you skipped it).
void  API_buildLightVPFar(const float* sunDir3);
bool  API_beginShadowPassFar();
void  API_endShadowPassFar(int screenW, int screenH);
bool  API_hasFarShadow();
// Mid cascade (between near and far; engine_config.toml shadow.midRadius). Same call shape as the far one:
//   API_buildLightVPMid(sunDir); if (API_beginShadowPassMid()) { draw...; API_endShadowPassMid(w,h); }
void  API_buildLightVPMid(const float* sunDir3);
bool  API_beginShadowPassMid();
void  API_endShadowPassMid(int screenW, int screenH);
bool  API_hasMidShadow();
float API_getMidShadowRadius();
void  API_setMidShadowActive(bool on);
float API_getFarShadowRadius();
void  API_setFarShadowActive(bool on);
extern float gLightVP2[16];   // far cascade light VP
extern float gLightVP3[16];   // mid cascade light VP
// Exposes the shadow map's depth texture for the Settings → "Shadow Debug
// View" toggle (DebugPanel.gs binds it to an ImageView to show it on-screen —
// this flag existed in EngineSettings before but was never actually wired to
// any visualization). Returns 0 before the shadow FBO/texture has been
// created yet (first frame or so).
GLuint API_getShadowMapTexture();
// Debug hitbox wireframes (Settings → "Show Hitboxes"). viewProj is the
// camera's combined view-projection matrix (16 floats, column-major, same
// convention as every other uMVP upload in this file).
void API_drawDebugWireSphere(float cx, float cy, float cz, float radius,
                              float r, float g, float b, const float* viewProj);
// Debug collider wireframes ([Debug] draw-colliders in engine_config.toml): `pts` is a GL_LINES list (2 points per segment,
// xyz each, world space), drawn through everything in one colour.
void API_drawDebugWireLines(const float* pts, int pointCount, float r, float g, float b, const float* viewProj);
void API_drawDebugWireLinesStatic(const float* pts, int pointCount, float r, float g, float b, const float* viewProj, bool changed);   // unchanging lines: uploaded once
void API_uploadLightVP();
// Runtime shadow control — call each frame before API_beginDraw.
// strength: 0=no shadow .. 1=fully dark.  bias: depth acne offset.
// pcfRadius: 0=hard/sharp, 1=default soft 3x3, 2=extra-soft.
void API_setShadowParams(float strength, float bias, float pcfRadius, float ambientFill = 0.60f);
extern float gLightVP[16];   // current light-space VP (set by API_buildLightVP)

// Restore GL state after all draw calls.
void API_endDraw   ();

// Skydome: pass VP with translation zeroed (rotation only).
void API_drawSkybox (const float* VP_noTranslation);

// Draw all static batches in one pass (geometry in world space, identity M).
// frustum + camera position: chunks outside the view are skipped, far chunks use their LOD copy.
void API_drawStaticBatches (const float* VP, const FrustumPlane* frustum, float camX, float camY, float camZ);
// depth-only draw of the chunks that touch the shadow area (circle of `radius` around cx,cz) into the current shadow map
void API_drawStaticBatchesShadow(float cx, float cz, float radius);
// A node drawn with a FULL model matrix (bone-attached props: weapon in the hand). Static meshes only.
void API_drawNodeMat(int meshIdx, const float* model, const float* V, const float* P, const FrustumPlane* frustum);
void API_drawNodeShadowMat(int meshIdx, const float* model);
void API_rebindShadowMaps();   // shadow pass skipped this frame: put the last maps back on texture units 1 / 2

// Draw one node's mesh at the given world position / rotation / scale.
// Applies frustum culling internally.
// hp is reserved for a damage-flash tint (currently unused).
void API_drawNode (int meshIdx,
                   float posX, float posY, float posZ,
                   float rotYDeg,
                   float scaleX, float scaleY, float scaleZ,
                   int hp,
                   const float* VP, const float* V, const float* P,
                   const FrustumPlane* frustum,
                   // Per-instance dynVBO (see API_getNodeDrawVBO) — pass 0 to
                   // fall back to the shared mesh VBO, same as the old behaviour.
                   GLuint overrideVBO = 0,
                  const float* gpuBones = nullptr, int gpuBoneVecs = 0,
                   // rgb + width (metres): draw a flat-coloured outline shell behind the mesh; nullptr / width 0 = none
                   const float* outlineRGBW = nullptr);

