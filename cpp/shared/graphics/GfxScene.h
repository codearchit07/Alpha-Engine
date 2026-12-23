// shared/graphics/GfxScene.h — DECLARATION ONLY (Stage 4.6). Neutral POD descriptions for the module's resource and scene
// API (design Section K2/K3/K8). No interface consumes them yet: IGraphicsService gains the matching methods in stages
// 6-7, after review. They exist now so the contract is compile-checked as plain data (no engine class, no GL type, no
// pointers into engine memory). Names and fields may still change before that review.
#pragma once
#include <cstdint>
#include "shared/graphics/GfxHandle.h"

namespace gfx {

struct SceneTag {};
struct RenderableTag {};
using SceneHandle = Handle<SceneTag>;
using RenderableHandle = Handle<RenderableTag>;

struct Transform { float m[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; };   // column-major 4x4
struct Bounds { float center[3] = {0,0,0}; float radius = 0; float aabbMin[3] = {0,0,0}; float aabbMax[3] = {0,0,0}; };

enum class StreamSemantic : uint8_t { Position, Normal, Tangent, Uv0, Uv1, Color, BoneIndices, BoneWeights };
enum class StreamFormat : uint8_t { Float2, Float3, Float4, Unorm8x4, Uint8x4, Uint16x4 };
enum class IndexFormat : uint8_t { None, U16, U32 };
constexpr uint32_t kMaxVertexStreams = 8;
struct VertexStreamDesc { StreamSemantic semantic = StreamSemantic::Position; StreamFormat format = StreamFormat::Float3; uint32_t offsetBytes = 0, strideBytes = 0; };
struct MeshDesc {
    VertexStreamDesc streams[kMaxVertexStreams];
    uint32_t streamCount = 0, vertexCount = 0, indexCount = 0;
    IndexFormat indexFormat = IndexFormat::None;
    Bounds bounds;
};

// Semantic pipeline key + variant bits; the backend maps them to programs (decision K-D8). No shader text crosses the API.
enum class PipelineKind : uint16_t { Opaque, AlphaTest, Transparent, Unlit, Sky, ShadowCaster };
constexpr uint32_t kMaterialTextureSlots = 8, kMaterialParams = 8;
struct MaterialDesc {
    PipelineKind pipeline = PipelineKind::Opaque;
    uint32_t variantBits = 0;
    TextureHandle textures[kMaterialTextureSlots];
    float params[kMaterialParams] = {0};
    uint8_t doubleSided = 0;
};

enum RenderableFlags : uint32_t { kRenderableStatic = 1, kRenderableCastsShadow = 2, kRenderableSkinned = 4, kRenderableTransparent = 8 };
struct RenderableDesc {
    MeshHandle mesh; MaterialHandle material; SkinHandle skin;
    Transform transform; Bounds bounds;
    uint32_t layerMask = 1, flags = 0, lodPolicy = 0;
};
struct TransformUpdate { RenderableHandle renderable; Transform transform; };

enum class ViewKind : uint8_t { Main, ShadowOnly, Reflection };
struct ViewDesc { ViewKind kind = ViewKind::Main; Transform view, projection; uint32_t layerMask = 0xFFFFFFFFu; };
struct FrameInput { uint32_t width = 0, height = 0; int64_t timeMicros = 0, deltaMicros = 0; ViewDesc mainView; };

}  // namespace gfx
