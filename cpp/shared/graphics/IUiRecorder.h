// shared/graphics/IUiRecorder.h — CPU-side UI command recording. Declaration only in Stage 1.
// Contract (R-1, R-2): recording never executes GL. When the current segment would overflow, the recorder seals it,
// submits it to the extension (which forwards it to IGfxBackend::drawUi) and continues in a fresh segment, preserving
// order, clip, blend and draw semantics. An individual command that cannot be represented is rejected and counted.
#pragma once
#include "shared/graphics/GfxTypes.h"

namespace gfx {

struct UiQuad {
    float x = 0, y = 0, w = 0, h = 0;
    float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
    uint32_t rgba = 0xFFFFFFFFu;
    TextureHandle texture;
    int layer = 0;
};

class IUiRecorder {
public:
    virtual ~IUiRecorder() = default;
    virtual void begin(uint32_t width, uint32_t height) = 0;
    virtual void setClip(const ClipRect& r) = 0;
    virtual void clearClip() = 0;
    virtual void setBlend(UiBlend b) = 0;
    virtual void quad(const UiQuad& q) = 0;
    // Same parameters as Font::drawText today: text, x, y, color, layer (bytes 32..127 drawn; no alignment/scale/clip).
    virtual void text(FontHandle font, const char* text, float x, float y, uint32_t rgba, int layer) = 0;
    virtual void end() = 0;                               // seals and submits the last segment
    virtual uint32_t segmentsSubmitted() const = 0;
    virtual uint32_t rejectedCommands() const = 0;        // R-2 diagnostic counter
};

}  // namespace gfx
