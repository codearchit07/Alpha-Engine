// shared/graphics/GfxUi.h — backend-neutral layout of the data inside one sealed UI segment (design item D4).
// UiSegment (GfxTypes.h) keeps its fields; this header defines what UiSegment::data points to, so a backend can decode a segment
// without guessing and without any change to IGfxBackend: drawUi(const UiSegment&) already carries everything.
//
//   segment.data          -> const UiSegmentPayload*  (valid ONLY for the duration of the drawUi call; copy what you keep)
//   payload.vertices      -> segment.vertexCount UiVertex  (recorder-owned; the commands index into it; vertices are never reordered)
//   payload.commands      -> segment.commandCount UiCommand, in EXECUTION ORDER (layer sorting is already applied)
//   segment.dataBytes     == vertexCount * sizeof(UiVertex) + commandCount * sizeof(UiCommand)   (bytes referenced, not sizeof payload)
//   segment.entryState    clip/blend the backend must establish BEFORE the first command; state commands change it from there.
// An empty segment (vertexCount == 0 and commandCount == 0) may have data == nullptr.
#pragma once
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include "shared/graphics/BackendResourceId.h"
#include "shared/graphics/GfxTypes.h"

namespace gfx {

constexpr uint32_t kUiQuadVertices = 6;   // a quad is two triangles
constexpr uint32_t kUiUsableQuadVertices = (kUiMaxSegmentVertices / kUiQuadVertices) * kUiQuadVertices;   // 131,070 vertices = 21,845 whole quads

// Fragment-mode selector carried per vertex (values match the UI shader of the legacy renderer).
constexpr float kUiModeSolid = 0.0f, kUiModeText = 1.0f, kUiModeImage = 2.0f, kUiModeRound = 3.0f, kUiModeShadow = 4.0f, kUiModeRing = 5.0f;

// 14 floats, same layout and order as the legacy Vertex of core/Batch.h.
struct UiVertex {
    float x, y;        // screen position
    float u, v;        // texture coordinate
    float lx, ly;      // position relative to the quad centre
    float hw, hh;      // half size
    float r, g, b, a;  // colour
    float mode;        // kUiMode*
    float radius;
};

enum class UiCmdKind : uint8_t { Draw, SetClip, ClearClip, SetBlend };

struct UiCommand {
    UiCmdKind kind = UiCmdKind::Draw;
    UiBlend blend = UiBlend::Alpha;          // SetBlend
    int32_t layer = 0;                       // Draw: the layer it was recorded with (informative; the order is already final)
    uint32_t vertStart = 0, vertCount = 0;   // Draw: a triangle-list range of payload.vertices
    BackendResourceId texture;               // Draw: null = untextured (the backend's own white texture)
    ClipRect clip;                           // SetClip
};

struct UiSegmentPayload {
    const UiVertex* vertices = nullptr;
    const UiCommand* commands = nullptr;
};

static_assert(sizeof(UiVertex) == 14 * sizeof(float), "UiVertex must stay 14 tightly packed floats");
static_assert(std::is_trivially_copyable<UiVertex>::value && std::is_trivially_copyable<UiCommand>::value, "segment data is plain data");
static_assert(kUiUsableQuadVertices == 131070, "capacity contract: 131,072 vertices, 131,070 usable for whole quads");

inline uint64_t uiSegmentDataBytes(uint32_t vertexCount, uint32_t commandCount) {
    return uint64_t(vertexCount) * sizeof(UiVertex) + uint64_t(commandCount) * sizeof(UiCommand);
}

// Consumer-side validation: true when every access a backend would make stays inside the segment. The extension refuses a
// segment that fails this check before any backend sees it; a backend may call it again.
inline bool uiSegmentWellFormed(const UiSegment& s) {
    if (s.vertexCount > kUiMaxSegmentVertices) return false;
    if (s.vertexCount == 0 && s.commandCount == 0) return s.dataBytes == 0;
    if (!s.data || s.dataBytes != uiSegmentDataBytes(s.vertexCount, s.commandCount)) return false;
    const UiSegmentPayload* p = static_cast<const UiSegmentPayload*>(s.data);
    if ((s.vertexCount && !p->vertices) || (s.commandCount && !p->commands)) return false;
    for (uint32_t i = 0; i < s.commandCount; ++i) {
        const UiCommand& c = p->commands[i];
        switch (c.kind) {
        case UiCmdKind::Draw:
            if (c.vertStart > s.vertexCount || c.vertCount > s.vertexCount - c.vertStart) return false;
            break;
        case UiCmdKind::SetClip:  if (c.clip.w < 0 || c.clip.h < 0) return false; break;
        case UiCmdKind::SetBlend: if (uint8_t(c.blend) > uint8_t(UiBlend::Opaque)) return false; break;
        case UiCmdKind::ClearClip: break;
        default: return false;
        }
    }
    return true;
}

}  // namespace gfx
