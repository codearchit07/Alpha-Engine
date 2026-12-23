#pragma once
// view/XmlUnits.h  --  value parsers of the XML UI format (dimensions, colours, gravity, orientation, text style). Std only: host-tested.
#include <string>
#include <string.h>
#include <stdlib.h>
#include <strings.h>

namespace XmlUnits {

enum class DimKind { Invalid, Match, Wrap, Dp, Sp, Px, Au };
struct Dim { DimKind kind = DimKind::Invalid; float value = 0.f; };

// "match_parent" / "fill_parent" / "wrap_content" / "24dp" / "14sp" / "10px" / "5au" / "12" (a bare number is dp)
inline Dim parseDim(const std::string& raw) {
    Dim d; std::string s = raw;
    while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
    size_t b = 0; while (b < s.size() && isspace((unsigned char)s[b])) b++;
    s = s.substr(b);
    if (!strcasecmp(s.c_str(), "match_parent") || !strcasecmp(s.c_str(), "fill_parent")) { d.kind = DimKind::Match; return d; }
    if (!strcasecmp(s.c_str(), "wrap_content")) { d.kind = DimKind::Wrap; return d; }
    if (s.empty()) return d;
    char* end = nullptr; const float v = strtof(s.c_str(), &end);
    if (end == s.c_str()) return d;
    while (*end == ' ') end++;
    if (!*end || !strcasecmp(end, "dp") || !strcasecmp(end, "dip")) d.kind = DimKind::Dp;
    else if (!strcasecmp(end, "sp")) d.kind = DimKind::Sp;
    else if (!strcasecmp(end, "px")) d.kind = DimKind::Px;
    else if (!strcasecmp(end, "au")) d.kind = DimKind::Au;
    else return d;
    d.value = v; return d;
}

// "#RGB" "#RGBA" "#RRGGBB" "#AARRGGBB" (Android order: alpha first) or white/black/transparent/red/green/blue/gray/grey/yellow/cyan/magenta.
inline bool parseColor(const std::string& raw, float rgba[4]) {
    static const struct { const char* n; unsigned c; } N[] = {
        {"white",0xFFFFFFFFu},{"black",0xFF000000u},{"transparent",0x00000000u},{"red",0xFFFF0000u},{"green",0xFF00FF00u},{"blue",0xFF0000FFu},
        {"gray",0xFF888888u},{"grey",0xFF888888u},{"yellow",0xFFFFFF00u},{"cyan",0xFF00FFFFu},{"magenta",0xFFFF00FFu} };
    unsigned v = 0; size_t L = raw.size();
    if (L && raw[0] == '#') {
        for (size_t i = 1; i < L; i++) if (!isxdigit((unsigned char)raw[i])) return false;
        std::string h = raw.substr(1);
        if (h.size() == 3 || h.size() == 4) { std::string e; for (char c : h) { e += c; e += c; } h = e; }          // #RGB -> #RRGGBB
        if (h.size() == 6) v = 0xFF000000u | (unsigned)strtoul(h.c_str(), nullptr, 16);
        else if (h.size() == 8) v = (unsigned)strtoul(h.c_str(), nullptr, 16);
        else return false;
    } else {
        bool found = false;
        for (const auto& e : N) if (!strcasecmp(raw.c_str(), e.n)) { v = e.c; found = true; break; }
        if (!found) return false;
    }
    rgba[3] = ((v >> 24) & 0xFF) / 255.f; rgba[0] = ((v >> 16) & 0xFF) / 255.f; rgba[1] = ((v >> 8) & 0xFF) / 255.f; rgba[2] = (v & 0xFF) / 255.f;
    return true;
}

// Same bit values as Gravity:: in view/View.h (the inflater static_asserts that).
constexpr int G_START = 0x01, G_END = 0x02, G_CENTER_H = 0x04, G_TOP = 0x10, G_BOTTOM = 0x20, G_CENTER_V = 0x40;
// "center" "center_horizontal|bottom" "start" "left" "right" "end" ...  Returns 0 for nothing recognised.
inline int parseGravity(const std::string& raw) {
    int bits = 0; std::string tok;
    auto flush = [&]() {
        if (tok.empty()) return;
        if (!strcasecmp(tok.c_str(), "center")) bits |= G_CENTER_H | G_CENTER_V;
        else if (!strcasecmp(tok.c_str(), "center_horizontal")) bits |= G_CENTER_H;
        else if (!strcasecmp(tok.c_str(), "center_vertical"))   bits |= G_CENTER_V;
        else if (!strcasecmp(tok.c_str(), "start") || !strcasecmp(tok.c_str(), "left"))  bits |= G_START;
        else if (!strcasecmp(tok.c_str(), "end")   || !strcasecmp(tok.c_str(), "right")) bits |= G_END;
        else if (!strcasecmp(tok.c_str(), "top"))    bits |= G_TOP;
        else if (!strcasecmp(tok.c_str(), "bottom")) bits |= G_BOTTOM;
        tok.clear();
    };
    for (char c : raw) { if (c == '|' || c == ',' || c == ' ') flush(); else tok += c; }
    flush(); return bits;
}

// 0 = vertical, 1 = horizontal, 2 = none (children are placed freely: x / y / anchor), -1 = not recognised
inline int parseOrientation(const std::string& raw) {
    if (!strcasecmp(raw.c_str(), "vertical")) return 0;
    if (!strcasecmp(raw.c_str(), "horizontal")) return 1;
    if (!strcasecmp(raw.c_str(), "none") || !strcasecmp(raw.c_str(), "free")) return 2;
    return -1;
}

// Same values as Anchor:: in view/View.h (static_assert in the inflater). -1 = not recognised, 0 = none.
inline int parseAnchor(const std::string& raw) {
    static const struct { const char* n; int v; } A[] = {
        {"none",0},{"top_left",1},{"top_center",2},{"top",2},{"top_right",3},{"center_left",4},{"left",4},{"center",5},
        {"center_right",6},{"right",6},{"bottom_left",7},{"bottom_center",8},{"bottom",8},{"bottom_right",9} };
    for (const auto& a : A) if (!strcasecmp(raw.c_str(), a.n)) return a.v;
    return -1;
}

struct TextStyle { bool bold = false, italic = false; };
inline TextStyle parseTextStyle(const std::string& raw) {
    TextStyle t; std::string tok;
    auto flush = [&]() { if (!strcasecmp(tok.c_str(), "bold")) t.bold = true; else if (!strcasecmp(tok.c_str(), "italic")) t.italic = true; tok.clear(); };
    for (char c : raw) { if (c == '|' || c == ',' || c == ' ') flush(); else tok += c; }
    flush(); return t;
}

} // namespace XmlUnits
