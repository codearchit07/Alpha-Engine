// extension/graphics/ui/UiRecorderPorts.h — the two ports the UI recorder needs from its host. Both are CPU-side and synchronous.
// The GraphicsExtension implements them through ExtensionUiBinding.h; tests implement them with fakes.
#pragma once
#include "shared/graphics/GfxHandle.h"
#include "shared/graphics/BackendResourceId.h"
#include "shared/graphics/GfxTypes.h"

namespace gfx {

// Untextured: the handle was the null handle (draw with the backend's white texture).
// Ok:         the texture is Ready in this instance; `native` is set.
// Rejected:   unusable (stale, other instance, not Ready, no context): the draw is dropped and counted.
enum class UiTexResolve : uint8_t { Untextured, Ok, Rejected };

class IUiTextureResolver {
public:
    virtual ~IUiTextureResolver() = default;
    virtual UiTexResolve resolve(TextureHandle h, BackendResourceId& native) = 0;
};

// Consumes one sealed segment SYNCHRONOUSLY: the segment and everything it points to are valid only until submit() returns.
// Returns false when the segment was refused (nothing was executed).
class IUiSegmentSink {
public:
    virtual ~IUiSegmentSink() = default;
    virtual bool submit(const UiSegment& seg) = 0;
};

// ---- Stage 6: text ------------------------------------------------------------------------------------------------------------
// One positioned glyph rectangle (screen pixels, y grows downwards) with its atlas UVs and the atlas page texture it samples.
struct UiGlyphQuad { float x = 0, y = 0, w = 0, h = 0, u0 = 0, v0 = 0, u1 = 1, v1 = 1; TextureHandle texture; };

// Receives the glyph quads of ONE text() call, synchronously, in drawing order. Valid only for the duration of layoutText().
class IUiGlyphEmitter {
public:
    virtual ~IUiGlyphEmitter() = default;
    virtual void glyph(const UiGlyphQuad& q) = 0;
};

enum class UiTextStatus : uint8_t { Ok, BadFont, BadText };
struct UiTextReport {
    UiTextStatus status = UiTextStatus::Ok;
    uint32_t glyphs = 0;       // quads emitted
    uint32_t missing = 0;      // code points without a glyph (policy applied)
    uint32_t notReady = 0;     // glyphs whose atlas page has no Ready texture yet (not drawn)
    bool empty = false;        // zero-length string (nothing to do)
    bool truncated = false;    // text longer than the provider's byte limit
};

// CPU-side text preparation (fonts, glyph cache, layout). Implemented by FontManager (extension/graphics/text); optional for the recorder.
class IUiTextProvider {
public:
    virtual ~IUiTextProvider() = default;
    virtual UiTextReport layoutText(FontHandle font, const char* utf8, float x, float baselineY, IUiGlyphEmitter& out) = 0;
};

}  // namespace gfx
