// extension/graphics/text/Utf8.h — strict UTF-8 decoding for the text layer. No allocation, no globals.
// Invalid input never reads past `end`: an invalid or truncated sequence consumes exactly ONE byte and yields U+FFFD with
// `valid == false`. Rejected: overlong forms, UTF-16 surrogates (U+D800..DFFF), values above U+10FFFF, stray continuation bytes.
#pragma once
#include <cstdint>

namespace gfx {

struct Utf8Result { uint32_t cp = 0xFFFDu; bool valid = true; };

inline Utf8Result utf8Next(const char*& p, const char* end) {
    const unsigned char b0 = (unsigned char)*p;
    Utf8Result r;
    auto bad = [&]() { ++p; r.cp = 0xFFFDu; r.valid = false; return r; };
    if (b0 < 0x80) { ++p; r.cp = b0; return r; }
    int n; uint32_t cp, minv;
    if ((b0 & 0xE0) == 0xC0)      { n = 1; cp = b0 & 0x1Fu; minv = 0x80u; }
    else if ((b0 & 0xF0) == 0xE0) { n = 2; cp = b0 & 0x0Fu; minv = 0x800u; }
    else if ((b0 & 0xF8) == 0xF0) { n = 3; cp = b0 & 0x07u; minv = 0x10000u; }
    else return bad();                                   // continuation byte or 0xF8..0xFF
    if (end - p <= n) return bad();                      // truncated
    for (int i = 1; i <= n; ++i) {
        const unsigned char b = (unsigned char)p[i];
        if ((b & 0xC0) != 0x80) return bad();
        cp = (cp << 6) | (b & 0x3Fu);
    }
    if (cp < minv || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) return bad();
    p += n + 1; r.cp = cp; return r;
}

}  // namespace gfx
