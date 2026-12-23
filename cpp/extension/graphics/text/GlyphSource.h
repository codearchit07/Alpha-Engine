// extension/graphics/text/GlyphSource.h — the port through which a host supplies glyph bitmaps (Stage 6).
// The module never links a font library: a FreeType (or any other) adapter lives in the HOST, outside shared/graphics and
// extension/graphics, and implements IGlyphSource. Tests use a deterministic synthetic source. Pure contract, standard library only.
#pragma once
#include <cstdint>

namespace gfx {

// Vertical metrics in pixels at the font's pixel size. descender is POSITIVE (distance below the baseline), as Font::descender().
struct FontMetrics {
    float ascender = 0, descender = 0, leading = 0, capHeight = 0;
    int pixelSize = 0;
    float lineHeight() const { return ascender + descender + leading; }   // Font::lineHeight(): ascender - (-descender) + leading
};

// One rasterized glyph: an 8-bit coverage bitmap (width x height, row stride `pitch` bytes), placed relative to the pen on the
// baseline: left = pen + bearingX, top = baselineY - bearingY. advance26_6 is the pen advance in 26.6 fixed point (FreeType's
// glyph->advance.x); the manager keeps the legacy integer truncation (advance >> 6).
struct GlyphBitmap {
    const uint8_t* data = nullptr;   // width*height coverage bytes (may be null only when width == 0 or height == 0)
    int width = 0, height = 0, pitch = 0;
    int bearingX = 0, bearingY = 0;
    int32_t advance26_6 = 0;
};

// Implementations must not call back into the graphics service or the FontManager.
class IGlyphSource {
public:
    virtual ~IGlyphSource() = default;
    virtual bool metrics(FontMetrics& out) = 0;                       // false = the source is unusable
    // false = this source has no glyph for the code point (a missing glyph, not an error). On true, `out.data` stays valid until the
    // manager has copied it and calls endRasterize() exactly once. A source that cannot rasterize at all returns false.
    virtual bool rasterize(uint32_t codepoint, GlyphBitmap& out) = 0;
    virtual void endRasterize() = 0;
};

}  // namespace gfx
