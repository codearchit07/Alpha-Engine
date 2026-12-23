// view/VectorRaster.cpp - see VectorRaster.h
#include "view/VectorRaster.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace VectorRaster {
namespace {

constexpr float kPi = 3.14159265358979f;
constexpr int   kSub = 4;                         // vertical sub-scanlines per pixel (horizontal coverage is exact)

// ── path parsing ────────────────────────────────────────────────────────────
struct Parser {
    const char* p; const char* end;
    bool ws() { while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == ',')) p++; return p < end; }
    bool number(float& out) {
        ws();
        if (p >= end) return false;
        const char* s = p;
        char* e = nullptr;
        const double v = strtod(s, &e);
        if (e == s || e > end) return false;
        out = (float)v; p = e;
        return true;
    }
    bool flag(float& out) {                        // an arc flag: one digit 0 / 1, may be glued to the next number ("a1 1 0 01.5 2")
        ws();
        if (p >= end || (*p != '0' && *p != '1')) return false;
        out = (*p == '1') ? 1.f : 0.f; p++;
        return true;
    }
    bool nextIsNumber() {
        ws();
        return p < end && (*p == '-' || *p == '+' || *p == '.' || (*p >= '0' && *p <= '9'));
    }
};

void addArc(Contour& c, Pt p0, float rx, float ry, float rotDeg, bool large, bool sweep, Pt p1) {
    if (rx == 0.f || ry == 0.f || (p0.x == p1.x && p0.y == p1.y)) { c.pts.push_back(p1); return; }
    rx = fabsf(rx); ry = fabsf(ry);
    const float phi = rotDeg * kPi / 180.f, cp = cosf(phi), sp = sinf(phi);
    const float dx = (p0.x - p1.x) * 0.5f, dy = (p0.y - p1.y) * 0.5f;
    const float x1 = cp * dx + sp * dy, y1 = -sp * dx + cp * dy;
    const float lam = (x1 * x1) / (rx * rx) + (y1 * y1) / (ry * ry);
    if (lam > 1.f) { const float s = sqrtf(lam); rx *= s; ry *= s; }
    const float num = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;
    const float den = rx * rx * y1 * y1 + ry * ry * x1 * x1;
    float co = den > 0.f ? sqrtf(std::max(0.f, num / den)) : 0.f;
    if (large == sweep) co = -co;
    const float cx1 = co * (rx * y1 / ry), cy1 = co * (-ry * x1 / rx);
    const float cx = cp * cx1 - sp * cy1 + (p0.x + p1.x) * 0.5f, cy = sp * cx1 + cp * cy1 + (p0.y + p1.y) * 0.5f;
    auto ang = [](float ux, float uy, float vx, float vy) {
        const float a = atan2f(ux * vy - uy * vx, ux * vx + uy * vy);
        return a;
    };
    const float th1 = ang(1.f, 0.f, (x1 - cx1) / rx, (y1 - cy1) / ry);
    float dth = ang((x1 - cx1) / rx, (y1 - cy1) / ry, (-x1 - cx1) / rx, (-y1 - cy1) / ry);
    if (!sweep && dth > 0.f) dth -= 2.f * kPi;
    if (sweep && dth < 0.f) dth += 2.f * kPi;
    const int steps = std::max(6, (int)(fabsf(dth) / (kPi / 18.f)) + 1);
    for (int i = 1; i <= steps; i++) {
        const float t = th1 + dth * (float)i / (float)steps;
        const float ex = rx * cosf(t), ey = ry * sinf(t);
        c.pts.push_back({cp * ex - sp * ey + cx, sp * ex + cp * ey + cy});
    }
    c.pts.back() = p1;
}

void addCubic(Contour& c, Pt p0, Pt p1, Pt p2, Pt p3) {
    const float len = hypotf(p1.x - p0.x, p1.y - p0.y) + hypotf(p2.x - p1.x, p2.y - p1.y) + hypotf(p3.x - p2.x, p3.y - p2.y);
    const int steps = std::min(48, std::max(8, (int)(len * 0.6f)));
    for (int i = 1; i <= steps; i++) {
        const float t = (float)i / (float)steps, u = 1.f - t;
        const float a = u * u * u, b = 3.f * u * u * t, cc = 3.f * u * t * t, d = t * t * t;
        c.pts.push_back({a * p0.x + b * p1.x + cc * p2.x + d * p3.x, a * p0.y + b * p1.y + cc * p2.y + d * p3.y});
    }
}

}  // namespace

bool parsePathData(const std::string& d, Path& out, std::string& err) {
    out.clear();
    Parser ps{d.c_str(), d.c_str() + d.size()};
    Pt cur{0.f, 0.f}, start{0.f, 0.f}, lastCtl{0.f, 0.f};
    char cmd = 0, prev = 0;
    auto openContour = [&](Pt at) { out.emplace_back(); out.back().pts.push_back(at); };
    while (ps.ws()) {
        const char ch = *ps.p;
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) { cmd = ch; ps.p++; }
        else if (cmd == 0) { err = "path data must start with a command"; return false; }
        else if (cmd == 'Z' || cmd == 'z') { err = std::string("unexpected '") + ch + "' after Z"; return false; }
        const bool rel = cmd >= 'a';
        const char up = (char)(rel ? cmd - 32 : cmd);
        auto need = [&](int n, float* v) {
            for (int i = 0; i < n; i++) { if (!ps.number(v[i])) { err = std::string("missing number for '") + cmd + "'"; return false; } }
            return true;
        };
        float v[7];
        if (up == 'Z') {
            if (!out.empty()) { out.back().closed = true; cur = start; }
            prev = 'Z'; cmd = 'Z'; continue;
        }
        if (out.empty() && up != 'M') { err = "path data must start with M"; return false; }
        switch (up) {
            case 'M': {
                if (!need(2, v)) return false;
                Pt p{v[0] + (rel ? cur.x : 0.f), v[1] + (rel ? cur.y : 0.f)};
                openContour(p); cur = start = p;
                cmd = rel ? 'l' : 'L';                           // further pairs are lines
                break;
            }
            case 'L': { if (!need(2, v)) return false; cur = {v[0] + (rel ? cur.x : 0.f), v[1] + (rel ? cur.y : 0.f)}; break; }
            case 'H': { if (!need(1, v)) return false; cur.x = v[0] + (rel ? cur.x : 0.f); break; }
            case 'V': { if (!need(1, v)) return false; cur.y = v[0] + (rel ? cur.y : 0.f); break; }
            case 'C': {
                if (!need(6, v)) return false;
                const float ox = rel ? cur.x : 0.f, oy = rel ? cur.y : 0.f;
                Pt c1{v[0] + ox, v[1] + oy}, c2{v[2] + ox, v[3] + oy}, e{v[4] + ox, v[5] + oy};
                if (out.back().closed) openContour(cur);
                addCubic(out.back(), cur, c1, c2, e); lastCtl = c2; cur = e; prev = 'C'; continue;
            }
            case 'S': {
                if (!need(4, v)) return false;
                const float ox = rel ? cur.x : 0.f, oy = rel ? cur.y : 0.f;
                Pt c1 = (prev == 'C') ? Pt{2.f * cur.x - lastCtl.x, 2.f * cur.y - lastCtl.y} : cur;
                Pt c2{v[0] + ox, v[1] + oy}, e{v[2] + ox, v[3] + oy};
                if (out.back().closed) openContour(cur);
                addCubic(out.back(), cur, c1, c2, e); lastCtl = c2; cur = e; prev = 'C'; continue;
            }
            case 'Q': {
                if (!need(4, v)) return false;
                const float ox = rel ? cur.x : 0.f, oy = rel ? cur.y : 0.f;
                Pt q{v[0] + ox, v[1] + oy}, e{v[2] + ox, v[3] + oy};
                Pt c1{cur.x + 2.f / 3.f * (q.x - cur.x), cur.y + 2.f / 3.f * (q.y - cur.y)};
                Pt c2{e.x + 2.f / 3.f * (q.x - e.x), e.y + 2.f / 3.f * (q.y - e.y)};
                if (out.back().closed) openContour(cur);
                addCubic(out.back(), cur, c1, c2, e); lastCtl = q; cur = e; prev = 'Q'; continue;
            }
            case 'T': {
                if (!need(2, v)) return false;
                Pt q = (prev == 'Q') ? Pt{2.f * cur.x - lastCtl.x, 2.f * cur.y - lastCtl.y} : cur;
                Pt e{v[0] + (rel ? cur.x : 0.f), v[1] + (rel ? cur.y : 0.f)};
                Pt c1{cur.x + 2.f / 3.f * (q.x - cur.x), cur.y + 2.f / 3.f * (q.y - cur.y)};
                Pt c2{e.x + 2.f / 3.f * (q.x - e.x), e.y + 2.f / 3.f * (q.y - e.y)};
                if (out.back().closed) openContour(cur);
                addCubic(out.back(), cur, c1, c2, e); lastCtl = q; cur = e; prev = 'Q'; continue;
            }
            case 'A': {
                float rx, ry, rot, la, sw, ex, ey;
                if (!ps.number(rx) || !ps.number(ry) || !ps.number(rot) || !ps.flag(la) || !ps.flag(sw) || !ps.number(ex) || !ps.number(ey)) {
                    err = "bad arc arguments"; return false;
                }
                Pt e{ex + (rel ? cur.x : 0.f), ey + (rel ? cur.y : 0.f)};
                if (out.back().closed) openContour(cur);
                addArc(out.back(), cur, rx, ry, rot, la != 0.f, sw != 0.f, e); cur = e; prev = 'A'; continue;
            }
            default: err = std::string("unknown path command '") + cmd + "'"; return false;
        }
        // M / L / H / V: add the point
        if (up != 'M') { if (out.back().closed) openContour(out.back().pts.front()); out.back().pts.push_back(cur); }
        prev = up;
        if (!ps.nextIsNumber() && up == 'M') { /* a lone M: a contour of one point, harmless */ }
    }
    return true;
}

namespace {

struct Edge { float x0, y0, x1, y1; };

void collectEdges(const std::vector<std::vector<Pt>>& polys, std::vector<Edge>& edges) {
    for (const auto& poly : polys) {
        const size_t n = poly.size();
        if (n < 2) continue;
        for (size_t i = 0; i < n; i++) {
            const Pt& a = poly[i]; const Pt& b = poly[(i + 1) % n];     // every polygon is closed
            if (a.y != b.y) edges.push_back({a.x, a.y, b.x, b.y});
        }
    }
}

// coverage 0..1 per pixel
void coverage(const std::vector<Edge>& edges, bool evenOdd, int W, int H, std::vector<float>& cov) {
    cov.assign((size_t)W * (size_t)H, 0.f);
    std::vector<std::pair<float, int>> xs;
    for (int py = 0; py < H; py++) {
        for (int k = 0; k < kSub; k++) {
            const float ys = (float)py + ((float)k + 0.5f) / (float)kSub;
            xs.clear();
            for (const Edge& e : edges) {
                const bool down = e.y1 > e.y0;
                const float lo = down ? e.y0 : e.y1, hi = down ? e.y1 : e.y0;
                if (ys < lo || ys >= hi) continue;
                const float t = (ys - e.y0) / (e.y1 - e.y0);
                xs.push_back({e.x0 + t * (e.x1 - e.x0), down ? 1 : -1});
            }
            if (xs.size() < 2) continue;
            std::sort(xs.begin(), xs.end());
            int wind = 0;
            for (size_t i = 0; i + 1 < xs.size(); i++) {
                wind += xs[i].second;
                const bool inside = evenOdd ? (((int)i + 1) & 1) != 0 : wind != 0;
                if (!inside) continue;
                float x0 = std::max(xs[i].first, 0.f), x1 = std::min(xs[i + 1].first, (float)W);
                if (x1 <= x0) continue;
                const int p0 = (int)x0, p1 = std::min((int)x1, W - 1);
                for (int px = p0; px <= p1; px++) {
                    const float a = std::max(x0, (float)px), b = std::min(x1, (float)px + 1.f);
                    if (b > a) cov[(size_t)py * (size_t)W + (size_t)px] += (b - a) / (float)kSub;
                }
            }
        }
    }
}

void blend(Bitmap& bmp, int x, int y, const Color4& c, float cov) {
    const float sa = std::min(1.f, std::max(0.f, c.a * cov));
    if (sa <= 0.f) return;
    uint8_t* d = &bmp.rgba[((size_t)y * (size_t)bmp.w + (size_t)x) * 4u];
    const float da = d[3] / 255.f;
    const float oa = sa + da * (1.f - sa);
    const float inv = oa > 0.f ? 1.f / oa : 0.f;
    d[0] = (uint8_t)std::min(255.f, (c.r * sa + (d[0] / 255.f) * da * (1.f - sa)) * inv * 255.f + 0.5f);
    d[1] = (uint8_t)std::min(255.f, (c.g * sa + (d[1] / 255.f) * da * (1.f - sa)) * inv * 255.f + 0.5f);
    d[2] = (uint8_t)std::min(255.f, (c.b * sa + (d[2] / 255.f) * da * (1.f - sa)) * inv * 255.f + 0.5f);
    d[3] = (uint8_t)std::min(255.f, oa * 255.f + 0.5f);
}

std::vector<std::vector<Pt>> toPixels(const Path& path, float sx, float sy) {
    std::vector<std::vector<Pt>> polys;
    for (const Contour& c : path) {
        if (c.pts.size() < 2) continue;
        std::vector<Pt> poly;
        poly.reserve(c.pts.size());
        for (const Pt& p : c.pts) poly.push_back({p.x * sx, p.y * sy});
        polys.push_back(std::move(poly));
    }
    return polys;
}

float signedArea(const std::vector<Pt>& p) {
    float a = 0.f;
    for (size_t i = 0; i < p.size(); i++) { const Pt& u = p[i]; const Pt& v = p[(i + 1) % p.size()]; a += u.x * v.y - v.x * u.y; }
    return a * 0.5f;
}

}  // namespace

void fillPath(Bitmap& bmp, const Path& path, const Fill& fill, float sx, float sy) {
    if (bmp.w <= 0 || bmp.h <= 0) return;
    const auto polys = toPixels(path, sx, sy);
    std::vector<Edge> edges;
    collectEdges(polys, edges);
    if (edges.empty()) return;
    std::vector<float> cov;
    coverage(edges, fill.evenOdd, bmp.w, bmp.h, cov);

    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    for (const auto& poly : polys) for (const Pt& p : poly) { minX = std::min(minX, p.x); maxX = std::max(maxX, p.x); minY = std::min(minY, p.y); maxY = std::max(maxY, p.y); }
    const float ang = fill.angleDeg * kPi / 180.f, dx = cosf(ang), dy = sinf(ang);
    const float cx = (minX + maxX) * 0.5f, cy = (minY + maxY) * 0.5f;
    const float extent = std::max(1e-3f, fabsf(dx) * (maxX - minX) + fabsf(dy) * (maxY - minY));
    for (int y = 0; y < bmp.h; y++) {
        for (int x = 0; x < bmp.w; x++) {
            const float cv = cov[(size_t)y * (size_t)bmp.w + (size_t)x];
            if (cv <= 0.f) continue;
            Color4 c = fill.c0;
            if (fill.gradient) {
                const float t = std::min(1.f, std::max(0.f, ((((float)x + 0.5f) - cx) * dx + (((float)y + 0.5f) - cy) * dy) / extent + 0.5f));
                c = {fill.c0.r + (fill.c1.r - fill.c0.r) * t, fill.c0.g + (fill.c1.g - fill.c0.g) * t,
                     fill.c0.b + (fill.c1.b - fill.c0.b) * t, fill.c0.a + (fill.c1.a - fill.c0.a) * t};
            }
            blend(bmp, x, y, c, std::min(cv, 1.f));
        }
    }
}

void strokePath(Bitmap& bmp, const Path& path, const Color4& color, float width, float sx, float sy) {
    if (bmp.w <= 0 || bmp.h <= 0 || width <= 0.f) return;
    const float hw = 0.5f * width * 0.5f * (sx + sy);
    if (hw <= 0.f) return;
    std::vector<std::vector<Pt>> shapes;
    auto addCircle = [&](Pt c) {
        std::vector<Pt> poly;
        const int n = 14;
        for (int i = 0; i < n; i++) { const float t = 2.f * kPi * (float)i / (float)n; poly.push_back({c.x + hw * cosf(t), c.y + hw * sinf(t)}); }
        shapes.push_back(std::move(poly));
    };
    for (const Contour& c : path) {
        const size_t n = c.pts.size();
        if (n < 1) continue;
        std::vector<Pt> pts;
        for (const Pt& p : c.pts) pts.push_back({p.x * sx, p.y * sy});
        const size_t segs = c.closed ? n : n - 1;
        for (size_t i = 0; i < segs; i++) {
            const Pt a = pts[i], b = pts[(i + 1) % n];
            const float dx = b.x - a.x, dy = b.y - a.y, len = hypotf(dx, dy);
            if (len < 1e-6f) continue;
            const float nx = -dy / len * hw, ny = dx / len * hw;
            std::vector<Pt> quad = {{a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}};
            shapes.push_back(std::move(quad));
        }
        for (const Pt& p : pts) addCircle(p);                              // round joins and caps
    }
    for (auto& s : shapes) if (signedArea(s) < 0.f) std::reverse(s.begin(), s.end());     // one orientation: the non-zero union
    std::vector<Edge> edges;
    collectEdges(shapes, edges);
    if (edges.empty()) return;
    std::vector<float> cov;
    coverage(edges, false, bmp.w, bmp.h, cov);
    for (int y = 0; y < bmp.h; y++)
        for (int x = 0; x < bmp.w; x++) {
            const float cv = cov[(size_t)y * (size_t)bmp.w + (size_t)x];
            if (cv > 0.f) blend(bmp, x, y, color, std::min(cv, 1.f));
        }
}

}  // namespace VectorRaster
