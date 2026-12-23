// shared/graphics/FramePlan.h — the single description of the rendering work of one frame, from extension to backend.
// Stage 4.6: contract skeleton. Stage 8.2b (v3): passes carry draws (geometry + material key + ranges), plus transform and palette tables.
//
// Contract
//  * Plain data. No GL/Vulkan type, no pointer into extension tables, no pointer into mutable scene storage. Backend
//    objects appear only as BackendResourceId tokens the extension never inspects.
//  * The plan and everything it points to live in one frame arena owned by the extension (extension/graphics/PlanArena.h).
//  * Snapshot: a plan describes the data committed before it was sealed. Changes arriving later belong to the next plan.
//    Destroying a resource after sealing never invalidates a sealed plan.
//  * Lifetime. Sealed by endFrame(). INLINE mode (the only mode implemented): the backend executes it inside
//    IGfxBackend::execute() called from finishFrame(); the arena is released when execute() returns. The backend must not
//    keep a pointer to the plan or into it after execute() returns; it copies what it needs.
//    DEFERRED mode (later, same contract): the plan stays alive until the backend confirms it has consumed it (CPU-side
//    consumption). That confirmation is not GPU completion and not presentation, which have their own fences.
//    A sealed plan that is never executed (abort, context loss, shutdown) is discarded and counted. A plan whose execute()
//    threw is failed: never retried, never presented (frame state Failed, recovery through abortFrame()).
//  * Resources. `resources` lists every backend object the plan depends on. The extension pins them from sealing until the
//    plan leaves its lifetime (consumed, discarded or failed); native destruction of a pinned object is deferred.
//  * Version. kContractVersion changes whenever this layout or its meaning changes (2: resource list, 3: draws + tables, 4: scene
//    environment + shadow cascades, 5: DrawCmd::alphaCut + ShadowEnv::pcfRadius, 6: skinned draws need a PosNormalUv8Skin8 geometry and a palette of 3 vec4 per bone, at most kMaxBoneVecs, 7: PassKind::Sky + SceneEnv::sky, 8: draw state (pipeline, topology, blend, depth bits, colour) and transient vertex streams (FramePlan::streams); additive, defaults
//    reproduce v7. A backend may skip a contract-valid draw it cannot execute, with one named, counted reason, never with a fallback pipeline, resource or state: valid is not
//    rendered). A backend declares the
//    version it implements (IGfxBackend::planContractVersion); a mismatch is refused when the context is created.
#pragma once
#include <cstdint>
#include "shared/graphics/BackendResourceId.h"
#include "shared/graphics/GfxTypes.h"

namespace gfx {

// Stage 8.2b (contract v3). A material is a KEY, not a backend object: the backend derives its shader variant and state from the
// flags and the texture. Geometry is non-indexed triangle lists (GeometryLayout::PosNormalUv8); firstVertex/vertexCount address it.
enum MaterialFlags : uint16_t {
    kMatAlphaTest = 1u << 0,    // sample alpha and discard
    kMatSkinned   = 1u << 1,    // the draw reads a bone palette range
    kMatPhaseAlpha = 1u << 2,   // belongs to the alpha phase (blended after the opaque phase)
    kMatDoubleSided = 1u << 3,  // v10: instanced draws only: back-face culling off for this draw (foliage leaves)
};
struct MaterialKey {
    BackendResourceId texture;   // null id = untextured
    uint16_t flags = 0;          // MaterialFlags
};
struct DrawCmd {
    BackendResourceId geometry;
    MaterialKey material;
    uint32_t firstVertex = 0, vertexCount = 0, instanceCount = 1;
    int32_t modelIndex = -1;      // index into FramePlan::transforms (16 floats, column-major); -1 = vertices are already in world space
    int32_t paletteOffset = -1;   // vec4 index into FramePlan::palette (kMatSkinned only); -1 otherwise
    uint32_t paletteVecs = 0;
    uint64_t sortKey = 0;
    float alphaCut = 0.0f;        // v5: alpha-test threshold 0..1 (the material's); 0 = the engine default (0.01). Applies to every draw (legacy parity)
    // v8 (stage 9.5): draw state. Defaults reproduce v7 behaviour exactly. Values are DrawPipeline / DrawTopology / DrawBlend / depth bits (GfxTypes.h).
    uint8_t pipeline = 0, topology = 0, blend = 0, depth = kDepthDefault;
    float color[4] = {1, 1, 1, 1};   // meaningful for the Flat pipeline only; every other pipeline carries the default
    int32_t instanceStream = -1;  // v10: index into FramePlan::streams of an Inst6 stream (one record per instance; instanceCount instances); -1 = a normal draw (instanceCount is then 1)
    int32_t streamIndex = -1;     // index into FramePlan::streams (the draw reads transient vertices; `geometry` is then null); -1 = geometry handle
};
// v8: one transient vertex stream of the frame (copied by the extension during submitPlan; read-only to the backend).
struct StreamPlan {
    uint32_t offset = 0;          // byte offset into FramePlan::streamData (a multiple of kStreamAlign)
    uint32_t bytes = 0;           // a multiple of the layout's vertex stride
    GeometryLayout layout = GeometryLayout::PosUvColor9;
};

// Stage 9.3a (contract v4). Everything a scene pass needs besides draws, as plain values: camera, sun, ambient, fog, tone mapping, two point
// lights and the shadow cascades. Backend-neutral names (the GL backend maps them to its own program inputs). Cascade 0 is the near map,
// 1 the mid map, 2 the far map. All floats must be finite (the extension rejects a submission otherwise); directions are unit length.
struct PointLightEnv {
    float position[3] = {0, 0, 0}, color[3] = {1, 1, 1};
    float intensity = 0.0f;              // 0 = off
    float radius = 10.0f;                // > 0
};
constexpr uint32_t kShadowCascades = 3;
constexpr uint32_t kMaxBoneVecs = 216;     // legacy GPU_BONE_VECS: 72 bones x 3 vec4 rows; a skinned draw's paletteVecs is a multiple of 3 and <= this
constexpr uint32_t kShadowMaxMapSize = 8192;
struct ShadowCascadeEnv {
    float lightViewProj[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};   // column-major, world -> light clip space
    uint32_t mapSize = 0;                // square depth map edge in texels, 1..kShadowMaxMapSize when the cascade is active
    float bias = 0.0f, texel = 0.0f;     // texel = 1 / mapSize
    uint32_t active = 0;                 // 1 = this cascade is rendered and sampled this frame
};
struct ShadowEnv {
    uint32_t enabled = 0;                // 0 = no shadows: the shadow passes of this plan are invalid, cascades ignored
    ShadowCascadeEnv cascade[kShadowCascades];   // cascade[0] must be active when enabled
    float range = 0.0f;                  // world radius of the near map around `centre` (max shadow distance)
    float centre[3] = {0, 0, 0};
    float strength = 1.0f, ambient = 0.0f;   // 0..1: shadow darkness, ambient kept inside shadow
    float pcfRadius = 0.0f;              // v5: shadow softness (legacy uShadowPCFRadius), >= 0; 0 = hard
};
// Contract v7. Parameters of a Sky pass (PassKind::Sky). The host supplies the dome geometry (any PosNormalUv8 mesh whose positions are
// directions; non-indexed triangle list) and the equirect texture as the pass's draws; only plain values live here. `viewProj` is the
// matrix the dome is transformed with (a host that wants an infinitely distant sky passes its view-projection with the view translation
// zeroed). Sun direction/colour and fog colour come from SceneEnv. Defaults = no haze, no procedural sun (sunSize >= 0.99999 means no disc).
struct SkyEnv {
    float viewProj[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};   // column-major
    float haze = 0.0f;                   // 0..1: how far the horizon haze (fog colour) reaches into the sky
    float sunSize = 1.0f;                // cos(angle) of the procedural sun disc edge, -1..1; >= 0.99999 = no disc
    float sunGlow = 0.0f;                // >= 0: procedural halo around the sun; 0 = off
};
struct SceneEnv {
    float viewProj[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};      // column-major
    float cameraPosition[3] = {0, 0, 0};
    float sunDirection[3] = {0, 1, 0};   // UNIT vector toward the sun
    float sunColor[3] = {1, 1, 1};
    float ambientColor[3] = {0, 0, 0}, groundTint[3] = {0, 0, 0};
    float hemiStrength = 0.0f, wrap = 0.0f;
    float exposure = 1.0f, invGamma = 1.0f / 2.2f;   // exposure >= 0, invGamma > 0
    float fogColor[3] = {0, 0, 0};
    float fogDensity = 0.0f;             // >= 0
    PointLightEnv point[2];
    float texLod[3] = {0, 0, 0};         // distance texture quality: start (m), 1 / length, extra mip levels (0 = off)
    float pbr[3] = {0, 0, 0};            // surface defaults: roughness, metallic, specular scale
    ShadowEnv shadow;
    SkyEnv sky;                          // v7: used by a Sky pass only
};

// Contract v9. Screen-space post effects, applied by the backend when the plan has a Post pass AND hasPost AND at least one effect is on (anyEffect). Defaults
// are the legacy PostFX::Settings defaults (every effect off), so a plan without a PostEnv is exactly a v8 plan. Values are finite and within the ranges
// postEnvValid() accepts (extension). `sceneScale` is the 3D render resolution as a fraction of the host viewport (the UI stays full-resolution).
struct PostEnv {
    uint32_t bloom = 0;                 // 0 / 1
    float bloomIntensity = 0.55f;       // >= 0
    float bloomThreshold = 0.62f;       // >= 0
    float bloomSoftKnee = 0.25f;        // >= 0
    float bloomRadius = 1.0f;           // >= 0
    float vignette = 0.0f;              // >= 0; 0 = off
    float chromatic = 0.0f;             // >= 0; fraction of the screen width
    float grain = 0.0f;                 // >= 0
    float sharpen = 0.0f;               // >= 0
    float sceneScale = 1.0f;            // [0.4, 1]
    float time = 0.0f;                  // grain seed, supplied by the host (the module keeps no hidden clock)
};

struct PassPlan {
    PassKind kind = PassKind::Scene;
    const DrawCmd* drawCmds = nullptr;   // arena memory
    uint32_t drawCmdCount = 0;
    uint8_t cascade = 0;                 // Shadow passes only: which cascade (env.shadow.cascade[cascade]) this pass renders; 0 otherwise
};

struct FramePlan {
    static constexpr uint32_t kContractVersion = 10;
    uint32_t contractVersion = kContractVersion;
    InstanceId instance = 0;
    uint32_t frameIndex = 0;
    uint32_t contextEpoch = 0;
    uint32_t viewportWidth = 0, viewportHeight = 0;
    float resolutionScale = 1.0f;        // ExtensionSettings value in force when the frame began
    const PassPlan* passes = nullptr;    // arena memory
    uint32_t passCount = 0;
    const BackendResourceId* resources = nullptr;   // arena memory, sorted, unique
    uint32_t resourceCount = 0;
    const float* transforms = nullptr;   // arena memory: transformCount x 16 floats
    uint32_t transformCount = 0;
    const float* palette = nullptr;      // arena memory: paletteVecs x 4 floats
    uint32_t paletteVecs = 0;
    const void* streamData = nullptr;    // v8: arena memory (16-byte aligned): all streams back to back; null when streamCount == 0
    uint32_t streamBytes = 0;            // total bytes of streamData
    const StreamPlan* streams = nullptr; // v8: arena memory
    uint32_t streamCount = 0;
    uint32_t hasEnv = 0;                 // 1 when `env` was submitted (required when the plan has a Scene or Shadow pass with draws)
    SceneEnv env;                        // by value (the plan lives in the arena); meaningful only when hasEnv
    uint32_t hasPost = 0;                // v9: 1 when `post` was submitted
    PostEnv post;                        // v9: by value; meaningful only when hasPost (applied at the plan's Post pass)
};

}  // namespace gfx
