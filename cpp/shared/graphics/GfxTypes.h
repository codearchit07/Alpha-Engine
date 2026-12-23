// shared/graphics/GfxTypes.h — value types shared by the engine, the graphics extension and backends.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "shared/graphics/BackendResourceId.h"
#include "shared/graphics/GfxHandle.h"

namespace gfx {

// Backend object identifiers are opaque tokens (BackendResourceId.h); the extension never inspects them.

enum class PixelFormat : uint8_t { RGBA8, R8 };
inline uint32_t bytesPerPixel(PixelFormat f) { return f == PixelFormat::R8 ? 1u : 4u; }

enum class ResourceState : uint8_t { Pending, Ready, Lost, Failed };
enum class FailReason : uint8_t { None, BudgetExceeded, InvalidArgument, InvalidHandle, SourceMissing, BackendFailed, NoCapacity, NoContext, InstanceClosed };
// Sky (contract v7) is appended so the numeric values of the older kinds do not change. A Sky pass is an ordinary pass of DrawCmds drawn
// with the sky pipeline: the host supplies the dome geometry and the equirect texture as handles and the parameters in SceneEnv::sky.
enum class PassKind : uint8_t { Shadow, Scene, Post, Ui, Sky };

struct PixelBlock {
    const uint8_t* data = nullptr;
    uint32_t width = 0, height = 0;
    PixelFormat format = PixelFormat::RGBA8;
};

// Computes pixels on demand. provide() fills `out`; endProvide() is always called once after a successful provide().
// Implementations must not call back into the graphics service.
class IResourceSource {
public:
    virtual ~IResourceSource() = default;
    virtual bool provide(PixelBlock& out) = 0;
    virtual void endProvide() = 0;
};

// Loads pixels from an asset path (used by RecreateKind::FromAsset). Same re-entrancy rule as IResourceSource.
class IAssetSource {
public:
    virtual ~IAssetSource() = default;
    virtual bool loadPixels(const char* path, PixelBlock& out) = 0;
    virtual void endLoad() = 0;
};

// How a texture is rebuilt after its context is lost.
enum class RecreateKind : uint8_t { Skip, Retained, FromSource, FromAsset };
struct RecreatePolicy {
    RecreateKind kind = RecreateKind::Skip;
    IResourceSource* source = nullptr;   // FromSource
    std::string assetPath;               // FromAsset
    static RecreatePolicy skip() { return {}; }
    static RecreatePolicy retained() { RecreatePolicy p; p.kind = RecreateKind::Retained; return p; }
    static RecreatePolicy fromSource(IResourceSource* s) { RecreatePolicy p; p.kind = RecreateKind::FromSource; p.source = s; return p; }
    static RecreatePolicy fromAsset(std::string path) { RecreatePolicy p; p.kind = RecreateKind::FromAsset; p.assetPath = std::move(path); return p; }
};

struct TextureDesc {
    uint32_t width = 0, height = 0;
    PixelFormat format = PixelFormat::RGBA8;
    bool linearFilter = true;
    bool mipmaps = false;
    bool wrapRepeat = false;          // texture coordinates outside 0..1 repeat (scene textures); default clamps (UI atlases). Honoured only for power-of-two sizes (ES2), otherwise clamped and counted
    RecreatePolicy policy;
};

// ---- Stage 8.2a: geometry upload. Plain vertex data the backend turns into a native object; the extension never inspects it. ----
// PosNormalUv8: 8 contiguous floats per vertex (x y z nx ny nz u v), triangle list, NON-indexed (same layout as the legacy GPUVert).
// Skin attributes are not part of this layout (bone palettes travel with the plan, 8.2b). A new layout is a new enumerator.
// PosNormalUv8Skin8 (stage 9.3c): 16 contiguous floats per vertex = the 8 above, then 4 bone indices (as floats) and 4 bone weights; the legacy
// GPU-skinning vertex (render/MeshSkinning.cpp, SKIN_STRIDE_BYTES). A kMatSkinned draw must use this layout; an unskinned draw may use either.
// v8 (stage 9.5): Pos3 = 3 floats (x y z), 12 B; PosUvColor9 = 9 floats (x y z, u v, r g b a), 36 B, the legacy particle/ribbon vertex order.
// v10 (stage 9.8): Inst6 = 6 floats (x y z, scale, sin(yaw), cos(yaw)), 24 B, the legacy foliage per-instance record. STREAM ONLY (a geometry of this layout is refused).
enum class GeometryLayout : uint8_t { PosNormalUv8, PosNormalUv8Skin8, Pos3, PosUvColor9, Inst6 };
inline uint32_t geometryVertexBytes(GeometryLayout l) {
    return l == GeometryLayout::PosNormalUv8 ? 32u : l == GeometryLayout::PosNormalUv8Skin8 ? 64u : l == GeometryLayout::Pos3 ? 12u : l == GeometryLayout::PosUvColor9 ? 36u : l == GeometryLayout::Inst6 ? 24u : 0u;
}
constexpr uint32_t kGeometryMaxVertices = 16u * 1024u * 1024u;   // sanity bound per object, in vertices (not a memory budget); bytes = vertexCount * geometryVertexBytes(layout): 512 MiB at 32 B, 1 GiB at 64 B (v8 layouts: 192 MiB at 12 B, 576 MiB at 36 B)

// ---- v8 (stage 9.5): draw state, vertex-count rules, stream limits. Raw uint8_t fields carry these values so that an out-of-range value can be
// detected and rejected by name; the enumerators below are the only legal values. ----
enum class DrawPipeline : uint8_t { Lit = 0, Unlit, Flat };
enum class DrawTopology : uint8_t { Triangles = 0, Lines };
enum class DrawBlend : uint8_t { Opaque = 0, Alpha, Additive };
constexpr uint8_t kDepthTest = 1, kDepthWrite = 2;
constexpr uint8_t kDepthBitsAll = kDepthTest | kDepthWrite;
constexpr uint8_t kDepthDefault = kDepthTest | kDepthWrite;
constexpr uint32_t kMaxStreamsPerFrame = 64;
constexpr uint32_t kMaxInstancesPerDraw = 65536;   // v10
constexpr uint32_t kMaxStreamBytesPerFrame = 8u * 1024u * 1024u;   // also the per-stream maximum
constexpr uint32_t kStreamAlign = 4;
// One rule each for every layer (extension submit, NullBackend, GlesBackend structural check): draw vertex count per topology, and the
// vertex count of a created geometry per layout (Pos3 has no multiple-of-3 rule: its draws are checked per topology).
inline bool drawVertexCountValid(DrawTopology t, uint32_t n) {
    return t == DrawTopology::Triangles ? (n != 0 && n % 3 == 0) : t == DrawTopology::Lines ? (n >= 2 && n % 2 == 0) : false;
}
// The default draw colour is opaque white; only the Flat pipeline carries another one. (A helper, not a static array: the no-global-state guard.)
inline bool drawColorIsDefault(const float* c) { return c[0] == 1.0f && c[1] == 1.0f && c[2] == 1.0f && c[3] == 1.0f; }
inline bool geometryCreateCountValid(GeometryLayout l, uint32_t n) {
    if (n == 0 || n > kGeometryMaxVertices) return false;
    return l == GeometryLayout::Pos3 ? true : n % 3 == 0;
}

struct GeometryBlock {
    const void* data = nullptr;
    uint32_t vertexCount = 0;
    GeometryLayout layout = GeometryLayout::PosNormalUv8;
};

// Computes vertex data on demand (static chunks re-baked after context loss, U-5). provide() fills `out`; endProvide() is
// always called once after a successful provide(). Implementations must not call back into the graphics service.
class IGeometrySource {
public:
    virtual ~IGeometrySource() = default;
    virtual bool provide(GeometryBlock& out) = 0;
    virtual void endProvide() = 0;
};

struct GeometryPolicy {            // RecreateKind::FromAsset is not valid for geometry
    RecreateKind kind = RecreateKind::Skip;
    IGeometrySource* source = nullptr;   // FromSource
    static GeometryPolicy skip() { return {}; }
    static GeometryPolicy retained() { GeometryPolicy p; p.kind = RecreateKind::Retained; return p; }
    static GeometryPolicy fromSource(IGeometrySource* s) { GeometryPolicy p; p.kind = RecreateKind::FromSource; p.source = s; return p; }
};

struct GeometryDesc {
    GeometryLayout layout = GeometryLayout::PosNormalUv8;
    uint32_t vertexCount = 0;
    GeometryPolicy policy;
};

struct Caps {
    bool ready = false;
    int maxTextureSize = 0;
    int maxAtlasSize = 512;
    bool instancing = false;   // v10: the backend can draw instanced geometry (GL ES 3 or EXT/ANGLE_instanced_arrays plus the entry points); an instanced draw is skipped by name otherwise
};

// Owned by the backend instance; applied at instance creation and re-applied on every context recreation.
struct BackendOptions {
    int shaderVariants = 0;
    int shadowFilterTaps = 0;
    int maxTextureSize = 0;
    bool operator==(const BackendOptions& o) const {
        return shaderVariants == o.shaderVariants && shadowFilterTaps == o.shadowFilterTaps && maxTextureSize == o.maxTextureSize;
    }
    bool operator!=(const BackendOptions& o) const { return !(*this == o); }
};

// Owned by the extension; staged and applied at the next beginFrame.
struct ExtensionSettings {
    float resolutionScale = 1.0f;
    int maxFramesInFlight = 1;
    uint32_t maxStreamsPerFrame = kMaxStreamsPerFrame;          // v8: per-frame limits, cumulative across the frame's submissions, reset at beginFrame
    uint32_t maxStreamBytesPerFrame = kMaxStreamBytesPerFrame;  // v8: also the per-stream maximum
};

struct GraphicsConfig {
    BackendOptions backend;
    ExtensionSettings extension;
    uint64_t retainedTextureBudgetBytes = 32ull * 1024 * 1024;   // Android default (U-3)
    // Per-instance policy for a violated internal contract (e.g. a handle from another instance reaching a hot path): the
    // violation is always counted (GraphicsStats::invariantViolations) and logged through HostServices::log; with this set the
    // process also aborts. There is no process-wide handler.
    uint64_t retainedGeometryBudgetBytes = 32ull * 1024 * 1024;  // separate from the texture budget (8.2a decision D-5)
    bool abortOnInvariant = false;
};

// What a runtime backend reconfiguration invalidated. The extension recreates the listed resource kinds.
enum ReconfigureEffects : uint32_t { kEffectNone = 0, kEffectPrograms = 1u << 0, kEffectTextures = 1u << 1 };

// ---- scene submission ----
struct DrawItem { TextureHandle texture; };
struct SceneSubmission {
    std::vector<DrawItem> items;
    bool shadows = true;
    bool post = true;
};
struct BackendDrawItem { BackendResourceId texture; };

// ---- UI recording / segmented execution (R-1, R-2) ----
constexpr uint32_t kUiMaxSegmentVertices = 131072;   // Batch::MAX_VERTS today; preserved
struct ClipRect { int x = 0, y = 0, w = 0, h = 0; };
enum class UiBlend : uint8_t { Alpha, Additive, Opaque };
struct UiState { bool clipEnabled = false; ClipRect clip; UiBlend blend = UiBlend::Alpha; };

// One sealed unit of recorded UI. Segments of one pass execute strictly in `sequence` order; `entryState`
// is the clip/blend state in effect when the segment began, so segment k+1 continues exactly where k ended.
struct UiSegment {
    uint32_t sequence = 0;
    UiState entryState;
    const void* data = nullptr;       // recorder-owned command/vertex storage, valid for the duration of the call
    uint32_t dataBytes = 0;
    uint32_t vertexCount = 0;
    uint32_t commandCount = 0;
};

}  // namespace gfx
