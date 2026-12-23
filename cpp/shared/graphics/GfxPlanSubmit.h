// shared/graphics/GfxPlanSubmit.h — what the engine side hands to IGraphicsService::submitPlan (stage 8.2b).
// Plain value data in terms of the service's own handles. Every pointer is valid only for the duration of the call; the extension copies
// what it keeps. Handles are validated per draw (instance, generation, Ready); a draw that fails is dropped and counted, never executed.
#pragma once
#include <cstdint>
#include "shared/graphics/GfxHandle.h"
#include "shared/graphics/FramePlan.h"
#include "shared/graphics/GfxTypes.h"

namespace gfx {

constexpr uint32_t kSubmitMaxPasses = 12;   // v9: 8 -> 12: a full frame is 3 shadow cascades + sky + scene + glass + transients + debug wires + post = 9
constexpr uint32_t kSubmitMaxDrawsPerPass = 1u << 20;
constexpr uint32_t kSubmitMaxTransforms = 1u << 20;
constexpr uint32_t kSubmitMaxPaletteVecs = 1u << 22;

// v8: one transient vertex stream. `data` is valid only during the submitPlan call (the extension copies it, C1).
struct StreamBlock {
    const void* data = nullptr;
    uint32_t bytes = 0;                  // a multiple of the layout's vertex stride; 0 is allowed (no draws)
    GeometryLayout layout = GeometryLayout::PosUvColor9;
};
struct SubmittedDraw {
    GeometryHandle geometry;
    TextureHandle texture;               // null = untextured
    uint16_t flags = 0;                  // MaterialFlags (FramePlan.h values)
    uint32_t firstVertex = 0, vertexCount = 0;   // within the geometry's vertex count, a whole number of triangles
    int32_t modelIndex = -1;             // index into PlanSubmission::transforms, or -1
    int32_t paletteOffset = -1;          // vec4 index into PlanSubmission::palette (skinned draws), or -1
    uint32_t paletteVecs = 0;
    uint64_t sortKey = 0;
    float alphaCut = 0.0f;               // v5: 0..1, 0 = engine default (see DrawCmd::alphaCut)
    // v8 (stage 9.5): defaults reproduce v7. For a stream draw (`stream >= 0`) firstVertex/vertexCount count vertices from the start of that stream and
    // `geometry` must stay null; `texture` keeps its meaning (Unlit only). The legal combinations are the tables of the v8 contract.
    int32_t stream = -1;                 // index into this call's streams; -1 = use `geometry`
    int32_t instanceStream = -1;         // v10: index into this call's streams of an Inst6 stream: an INSTANCED draw of `geometry` (Scene pass, Lit, alpha-test only) with `instanceCount` instances; -1 = normal (instanceCount must be 1)
    uint32_t instanceCount = 1;
    uint8_t pipeline = 0, topology = 0, blend = 0, depth = kDepthDefault;   // DrawPipeline / DrawTopology / DrawBlend / depth bits
    float color[4] = {1, 1, 1, 1};       // Flat only; every other pipeline must carry the default
};
struct SubmittedPass {
    PassKind kind = PassKind::Scene;     // Shadow, Scene, Sky (v7) or Post (v9, no draws): the UI is recorded through the UI segments
    const SubmittedDraw* draws = nullptr;
    uint32_t drawCount = 0;
    uint8_t cascade = 0;                 // Shadow passes: 0 near, 1 mid, 2 far (each cascade at most once per frame); 0 for Scene and Sky; 0 for Scene and Sky
};
struct PlanSubmission {
    const SubmittedPass* passes = nullptr;
    uint32_t passCount = 0;
    const float* transforms = nullptr;   // transformCount x 16 floats
    uint32_t transformCount = 0;
    const float* palette = nullptr;      // paletteVecs x 4 floats
    uint32_t paletteVecs = 0;
    const PostEnv* post = nullptr;       // v9: post-effect settings; used by the submission's Post pass (at most one, after every other pass)
    const SceneEnv* env = nullptr;       // stage 9.3a: scene environment (camera, lights, fog, shadow cascades); nullptr = none
    const StreamBlock* streams = nullptr;   // v8: transient vertex streams (copied during the call)
    uint32_t streamCount = 0;
};

}  // namespace gfx
