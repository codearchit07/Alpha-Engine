#pragma once
// =============================================================================
// render/RenderInternal.h  -  PRIVATE to the render/*.cpp files (the public API is render/RenderAPI.h)
// =============================================================================
// The asset + GPU renderer used to be one 2,000-line file (render/*.cpp). It is now split by purpose:
//   RenderGlobals.cpp   the shared GPU state (programs, uniform locations, shadow maps, sky, staging buffers)
//   TextureLoader.cpp   API_loadTexture
//   ObjLoader.cpp       OBJ meshes
//   GltfMeshLoader.cpp  GLTF / GLB meshes + animation clips
//   MeshSkinning.cpp    CPU / GPU skinning, per-node animation state, bone packing
//   SkyAndLighting.cpp  skydome + sun / fog lighting values
//   StaticBatching.cpp  baking static meshes into batches
//   FrustumCulling.cpp  frustum planes + sphere test
//   RenderInit.cpp      API_init (shaders, ground, sky sphere) / resize / destroy
//   DrawCalls.cpp       draw-call helpers (ground, skybox, nodes)
//   ShadowPass.cpp      cascaded shadow maps (near + far) and the shadow uniforms
//   DebugDraw.cpp       hitbox wireframes
// =============================================================================
#include "render/RenderAPI.h"
#include "render/PostFX.h"
#include "render/GLCallWrapper.h"
#include "render/UniformMirror.h"   // glUseProgram / glUniform* record the scene program's uniforms so its variants can be brought up to date (SceneVariants.cpp)
#include "animation/Animation3D.h"
#include "math/Vectors.h"
#include "math/Geometry.h"
#include <math.h>      // were reachable through world/Collider.h; kept so render/ files compile unchanged
#include <string.h>
#include <stdlib.h>
#include <chrono>
#include "nodes/Nodes.h"          // Node3D (used by API_bakeBatch, skinning)
#include "nodes/NodeMatrix.h"     // nodeModelMatrix (StaticBatching)
#include "render/TextureCache.h"   // TEXTURES — disk-backed texture cache
#include "render/LightSystem.h"    // gLightData / LightSystem_apply()
#include "foundation/EngineSettings.h"    // gSettings.shadow (resolution / far cascade)
#include "loaders/AssetCache.h"     // AssetCache_hasMesh / loadMesh / saveMesh
#include "render/ProgramCache.h"   // ProgramCache_getProgram — disk binary shader cache
#include "foundation/MemoryManager.h"  // MM_ALLOC/MM_FREE/gLoadArena/gPersistArena
#include "io/FileSystem.h"             // FileSystem::openAsset / readFile (used from line ~224 on)
#include <android/asset_manager.h>
#include <android/log.h>
#include <GLES2/gl2.h>
#include <math.h>
#include "math/MatrixMath.h"
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <stdint.h>
#include "stb_image.h"
#include "compat/CompatRenderer.h"
#include "compat/GLGuard.h"

#undef  TAG
#define TAG "API"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)
#define LOGW(...) Log_write(ANDROID_LOG_WARN, TAG, __VA_ARGS__)

// Staging buffers for OBJ / GLTF loading. Reduced from 131072/262144: mobile models rarely exceed 20k verts.
// Frees ~11 MB of RAM that was permanently held with the old values.
#define STAGE_VERTS  32768
#define STAGE_FACES  131072   // raised from 65536: Walking.gltf has 84816 verts
struct StgV3 { float x,y,z; };
struct StgV2 { float u,v;   };

static const int SKIN_STRIDE_BYTES = 16 * (int)sizeof(float);   // pos3 norm3 uv2 joints4 weights4

// The shaders declare "#define GPU_BONE_VECS 216". On a GPU whose vertex-uniform limit can't hold that, shrink it to 3
// (in place, same length) so the program still links; skinning then simply stays on the CPU.
static inline void patchBoneVecs(char* src) {
    if (!src) return;
    char* p = strstr(src, "GPU_BONE_VECS 216");
    if (p) { p += strlen("GPU_BONE_VECS "); memcpy(p, "  3", 3); }
}

// Shared renderer state (defined in RenderGlobals.cpp). Its own namespace so a same-named global elsewhere can never
// collide with it at link time.
namespace RenderInternal {
extern GLint gLocCamPos;   // uCamPos (fog distance origin)
extern GLint gLocInstPos, gLocInstRot, gLocInstanced;   // aInstPos / aInstRot / uInstanced (the scene program's instancing inputs; -1 = not available)
extern GLint gLocAlphaCut;   // uAlphaCut (per-material alpha test)
extern GLint gLocJoints, gLocWeights, gLocBones, gLocSkinned, gLocOutline;   // scene program
extern GLint gShLocJoints, gShLocWeights, gShLocBones, gShLocSkinned;   // shadow program
extern bool gGpuSkinAvail;   // scene program links with skinning + enough uniform space
extern bool gGpuSkinShadowOk;   // shadow program has the skinning inputs too
extern bool gGpuSkinEnabled;   // runtime switch (Debug panel)
extern GLuint gShadowFBO;   // framebuffer for depth-only pass
extern GLuint gShadowTex;   // depth texture (OES_depth_texture)
extern GLuint gShadowColorTex;   // dummy RGBA colour attachment (required by some drivers)
extern GLuint gShadowProg;   // depth-only vertex program
extern GLuint gPrepassProg;  // depth pre-pass program of the static chunks (aPos = attribute 0, aUV = attribute 2)
extern GLint  gPreLocMVP, gPreLocCut;
extern int SHADOW_RES;   // near cascade texels/side; set from engine_config.toml shadow.resolution in API_init
extern float gShadowCentreX, gShadowCentreY, gShadowCentreZ;
extern GLint gShadowLocMVP;
extern GLint gShadowSceneLoc_lightVP;
extern GLint gShadowSceneLoc_shadowMap;
extern GLint gShadowSceneLoc_strength;   // uShadowStrength  — runtime-settable
extern GLint gShadowSceneLoc_bias;   // uShadowBias      — runtime-settable
extern GLint gShadowSceneLoc_pcfRadius;   // uShadowPCFRadius — sharpness knob
extern bool gShadowSupported;
extern GLint gShadowSceneLoc_texel;   // uShadowTexel   — 1/SHADOW_RES
extern GLint gShadowSceneLoc_ambFill;   // uShadowAmbient — ambient kept inside shadow
extern GLuint gShadowFBO3;        // mid cascade (unit 3)
extern GLuint gShadowTex3;
extern GLuint gShadowColorTex3;
extern int gShadowRes3;
extern bool gShadowMidReady;
extern float gMidBiasNorm;
extern float gMidRadiusUsed;
extern GLint gShadowSceneLoc_lightVP3;
extern GLint gShadowSceneLoc_shadowMap3;
extern GLint gShadowSceneLoc_midOn;
extern GLint gShadowSceneLoc_midTexel;
extern GLint gShadowSceneLoc_midBias;
extern GLuint gShadowFBO2;
extern GLuint gShadowTex2;
extern GLuint gShadowColorTex2b;
extern int gShadowRes2;
extern bool gShadowFarReady;
extern float gFarBiasNorm;   // depth bias in normalised light-depth units
extern float gFarRadiusUsed;
extern const float* gCurShadowVP;   // matrix API_drawNodeShadow() uses (near or far)
extern GLint gShadowSceneLoc_lightVP2;
extern GLint gShadowSceneLoc_shadowMap2;
extern GLint gShadowSceneLoc_farOn;   // uFarShadowOn
extern GLint gShadowSceneLoc_centre;  // uShadowCentre
extern GLint gShadowSceneLoc_range;   // uShadowRange
extern float gShadowRangeR;
extern GLint gShadowSceneLoc_farTexel;   // uFarTexel
extern GLint gShadowSceneLoc_farBias;   // uFarBias
extern GLuint gSkyProg;
extern GLuint gSkyVBO;
extern int gSkyVertCount;
extern GLuint gSkyTex;
extern GLint gSkyLocVP;
extern GLint gSkyLocTex;
extern GLint gSkyLocPos;
extern GLint gSkyLocSunDir, gSkyLocSunCol, gSkyLocFog, gSkyLocHaze, gSkyLocSunSize, gSkyLocSunGlow;
extern StgV3* stgPos;
extern int stgPosN;
extern StgV2* stgUV;
extern int stgUVN;
extern StgV3* stgNorm;
extern int stgNormN;
extern GPUVert* stgVert;
extern int stgVertN;

// shared between files
extern Node3D* gAnimNodes[512];            // nodes that own an animator (GltfMeshLoader.cpp, used by MeshSkinning.cpp)
extern int     gAnimNodeCount;
bool   ensureSkinVBO(Mesh& m);             // MeshSkinning.cpp
GLuint compileShader(GLenum type, const char* src);   // RenderInit.cpp
void   bindVBOAttribs(GLuint vbo);         // DrawCalls.cpp
}  // namespace RenderInternal
using namespace RenderInternal;
