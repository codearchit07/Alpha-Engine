#pragma once
// =============================================================================
// view/VectorRaster.h  -  a small CPU vector rasterizer for the style files (assets/Styles/*.xml, <vector><path pathData="..."/></vector>).
//
//   parsePathData   an Android / SVG path string (M m L l H h V v C c S s Q q T t A a Z z) -> polylines (curves and arcs are flattened)
//   fillPath        anti-aliased fill (non-zero or even-odd), a flat colour or a linear gradient
//   strokePath      anti-aliased stroke with round joins and caps
//   Bitmap          straight (non-premultiplied) RGBA, drawn over with source-over blending
//
// No GL and no engine includes: the result is uploaded as a texture by the caller (XmlUI style files), and this file is covered by a host test
// (tests/test_vector_raster.cpp). Paths are in "viewport" units; sx / sy scale them to bitmap pixels.
// =============================================================================
#include <cstdint>
#include <string>
#include <vector>

namespace VectorRaster {

struct Pt { float x = 0.f, y = 0.f; };
struct Contour { std::vector<Pt> pts; bool closed = false; };
using Path = std::vector<Contour>;

struct Color4 { float r = 0.f, g = 0.f, b = 0.f, a = 0.f; };

struct Fill {
    Color4 c0;                       // the colour (the start colour of a gradient)
    Color4 c1;                       // the end colour of a gradient
    bool   gradient = false;
    float  angleDeg = 90.f;          // 0 = left -> right, 90 = top -> bottom (screen angles)
    bool   evenOdd  = false;
};

struct Bitmap {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;       // w * h * 4, straight alpha
    Bitmap() {}
    Bitmap(int W, int H) : w(W), h(H), rgba((size_t)W * (size_t)H * 4u, 0) {}
};

// false + err on a malformed string (the path parsed so far is kept in `out`)
bool parsePathData(const std::string& d, Path& out, std::string& err);

void fillPath(Bitmap& bmp, const Path& path, const Fill& fill, float sx, float sy);
void strokePath(Bitmap& bmp, const Path& path, const Color4& color, float width, float sx, float sy);

}  // namespace VectorRaster
