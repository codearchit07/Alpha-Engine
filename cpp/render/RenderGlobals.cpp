// =============================================================================
// render/RenderGlobals.cpp  -  the shared GPU state of the renderer (declared in RenderAPI.h / RenderInternal.h)
// =============================================================================
#include <unordered_set>
#include "render/RenderInternal.h"

Mesh          gMeshes[MAX_MESHES];
int           gMeshCount   = 0;
AAssetManager* gAPIMgr     = nullptr;

GLint   API_loc_aPos=-1, API_loc_aNorm=-1, API_loc_aUV=-1;
GLint   API_loc_uMVP=-1, API_loc_uModel=-1, API_loc_uTex=-1, API_loc_uTint=-1;
GLint   API_loc_uSunDir=-1, API_loc_uSunColor=-1, API_loc_uAmbient=-1;
GLint   API_loc_uExposure=-1, API_loc_uFogColor=-1, API_loc_uFogDensity=-1;

// ── GPU skinning state ───────────────────────────────────────────────────────

// The shaders declare "#define GPU_BONE_VECS 216". On a GPU whose vertex-uniform
// limit can't hold that, shrink it to 3 (in place — same length) so the program
// still links; skinning then simply stays on the CPU.
GLuint  API_gProg       = 0;
GLuint  API_gWhiteTex   = 0;


// ── Shadow map ────────────────────────────────────────────────────────────────
float gLightVP[16]       = {};  // orthographic light-space VP matrix (extern in render/RenderAPI.h)
// Shadow centre — set via API_setShadowCentre() before API_buildLightVP()
// Scene-shader locations for shadow

// ── Far shadow cascade ───────────────────────────────────────────────────────
// A second, coarser ortho shadow map that follows the player like the near
// one but spans a much larger area (engine_config.toml shadow.farRadius), so sun
// shadows exist everywhere on the map, not just within shadow.radius of the
// player. The scene shader uses the near map where it covers and the far map
// everywhere else (with a short blend at the seam).
float gLightVP2[16]             = {};        // far cascade light VP (extern in render/RenderAPI.h)
float gLightVP3[16]             = {};        // mid cascade light VP (extern in render/RenderAPI.h)



StaticBatch gBatches[MAX_BATCHES];
int         gBatchCount = 0;
bool        gNodeBatched[MAX_NODES_BATCHED];

// ── Skydome ───────────────────────────────────────────────────────────────────

// ── Staging buffers for OBJ / GLTF loading ────────────────────────────────────
// Reduced from 131072/262144 — mobile models rarely exceed 20k verts.
// Frees ~11 MB of RAM that was permanently held since the old values.


namespace RenderInternal {
GLint gLocCamPos = -1;   // uCamPos (fog distance origin)
GLint gLocInstPos = -1, gLocInstRot = -1, gLocInstanced = -1;
GLint gLocAlphaCut = -1;   // uAlphaCut (per-material alpha test)
GLint gLocJoints = -1, gLocWeights = -1, gLocBones = -1, gLocSkinned = -1, gLocOutline = -1;   // scene program
GLint gShLocJoints = -1, gShLocWeights = -1, gShLocBones = -1, gShLocSkinned = -1;   // shadow program
bool gGpuSkinAvail = false;   // scene program links with skinning + enough uniform space
bool gGpuSkinShadowOk = true;   // shadow program has the skinning inputs too
bool gGpuSkinEnabled = true;   // runtime switch (Debug panel)
GLuint gShadowFBO = 0;   // framebuffer for depth-only pass
GLuint gShadowTex = 0;   // depth texture (OES_depth_texture)
GLuint gShadowColorTex = 0;   // dummy RGBA colour attachment (required by some drivers)
GLuint gShadowProg = 0;   // depth-only vertex program
GLuint gPrepassProg = 0;  // depth pre-pass program of the static chunks (alpha-tested, no colour); 0 = pre-pass unavailable
GLint  gPreLocMVP = -1, gPreLocCut = -1;
int SHADOW_RES = 2048;   // near cascade texels/side; set from engine_config.toml shadow.resolution in API_init
float gShadowCentreX = 0.f, gShadowCentreY = 0.f, gShadowCentreZ = 0.f;
GLint gShadowLocMVP = -1;
GLint gShadowSceneLoc_lightVP = -1;
GLint gShadowSceneLoc_shadowMap = -1;
GLint gShadowSceneLoc_strength = -1;   // uShadowStrength  — runtime-settable
GLint gShadowSceneLoc_bias = -1;   // uShadowBias      — runtime-settable
GLint gShadowSceneLoc_pcfRadius = -1;   // uShadowPCFRadius — sharpness knob
bool gShadowSupported = false;
GLint gShadowSceneLoc_texel = -1;   // uShadowTexel   — 1/SHADOW_RES
GLint gShadowSceneLoc_ambFill = -1;   // uShadowAmbient — ambient kept inside shadow
// Mid cascade (between the near map and the far map): texture unit 3
GLuint gShadowFBO3 = 0;
GLuint gShadowTex3 = 0;
GLuint gShadowColorTex3 = 0;
int gShadowRes3 = 1024;
bool gShadowMidReady = false;
float gMidBiasNorm = 0.0005f;
float gMidRadiusUsed = 70.f;
GLint gShadowSceneLoc_lightVP3 = -1;
GLint gShadowSceneLoc_shadowMap3 = -1;
GLint gShadowSceneLoc_midOn = -1;
GLint gShadowSceneLoc_midTexel = -1;
GLint gShadowSceneLoc_midBias = -1;
GLuint gShadowFBO2 = 0;
GLuint gShadowTex2 = 0;
GLuint gShadowColorTex2b = 0;
int gShadowRes2 = 1024;
bool gShadowFarReady = false;
float gFarBiasNorm = 0.0005f;   // depth bias in normalised light-depth units
float gFarRadiusUsed = 160.f;
const float* gCurShadowVP = gLightVP;   // matrix API_drawNodeShadow() uses (near or far)
GLint gShadowSceneLoc_lightVP2 = -1;
GLint gShadowSceneLoc_shadowMap2 = -1;
GLint gShadowSceneLoc_farOn = -1;   // uFarShadowOn
GLint gShadowSceneLoc_centre = -1;  // uShadowCentre
GLint gShadowSceneLoc_range  = -1;  // uShadowRange
float gShadowRangeR = 0.f;          // world radius of the near shadow map (engine_config.toml shadow.radius)
GLint gShadowSceneLoc_farTexel = -1;   // uFarTexel
GLint gShadowSceneLoc_farBias = -1;   // uFarBias
GLuint gSkyProg = 0;
GLuint gSkyVBO = 0;
int gSkyVertCount = 0;
GLuint gSkyTex = 0;
GLint gSkyLocVP = -1;
GLint gSkyLocTex = -1;
GLint gSkyLocPos = -1;
GLint gSkyLocSunDir = -1, gSkyLocSunCol = -1, gSkyLocFog = -1, gSkyLocHaze = -1, gSkyLocSunSize = -1, gSkyLocSunGlow = -1;
StgV3* stgPos = nullptr;
int stgPosN = 0;
StgV2* stgUV = nullptr;
int stgUVN = 0;
StgV3* stgNorm = nullptr;
int stgNormN = 0;
GPUVert* stgVert = nullptr;
int stgVertN = 0;

Node3D* gAnimNodes[512];
int     gAnimNodeCount = 0;
}  // namespace RenderInternal

// Declared at global scope in RenderAPI.h (the loaders call them), so they must be defined outside RenderInternal.
namespace { std::unordered_set<unsigned> sOpaqueTex; }
void API_markTextureOpaque(unsigned tex) { sOpaqueTex.insert(tex); }
bool API_isTextureOpaque(unsigned tex)   { return sOpaqueTex.count(tex) != 0; }
