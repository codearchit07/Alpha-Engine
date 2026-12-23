// =============================================================================
// world/LineBuild.cpp  -  Line3D: scene attributes, ribbon geometry, and the draw pass.
// =============================================================================
#include "world/WorldInternal.h"
#include "world/LineBuild.h"
#include "nodes/NodeMatrix.h"
#include "render/LineRenderer.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace TDWorld {
namespace {

bool ieq(const std::string& a, const char* b) { return !strcasecmp(a.c_str(), b); }
bool truthy(const std::string& v) { return ieq(v, "true") || v == "1" || ieq(v, "yes"); }

int parseFloats(const std::string& v, float* out, int maxN) {
    char tmp[256]; strncpy(tmp, v.c_str(), 255); tmp[255] = 0;
    for (char* c = tmp; *c; c++) if (*c == ',') *c = ' ';
    int n = 0; char* save = nullptr;
    for (char* t = strtok_r(tmp, " \t", &save); t && n < maxN; t = strtok_r(nullptr, " \t", &save)) out[n++] = (float)atof(t);
    return n;
}

// "x,y,z; x,y,z; ..." (also newlines between the points)
void parsePoints(const std::string& v, std::vector<Vector3>& out) {
    out.clear();
    std::string cur;
    auto flush = [&]() {
        float f[3] = {0, 0, 0};
        if (parseFloats(cur, f, 3) == 3) out.push_back(Vector3(f[0], f[1], f[2]));
        cur.clear();
    };
    for (char ch : v) { if (ch == ';' || ch == '\n') flush(); else cur += ch; }
    flush();
}

inline Vector3 sub(const Vector3& a, const Vector3& b) { return Vector3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline Vector3 add(const Vector3& a, const Vector3& b) { return Vector3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline Vector3 mul(const Vector3& a, float s) { return Vector3(a.x * s, a.y * s, a.z * s); }
inline float   dot(const Vector3& a, const Vector3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vector3 cross(const Vector3& a, const Vector3& b) { return Vector3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
inline float   len(const Vector3& a) { return sqrtf(dot(a, a)); }
inline Vector3 norm(const Vector3& a, const Vector3& fallback) { const float l = len(a); return l > 1e-6f ? mul(a, 1.f / l) : fallback; }

// one sample of the (smoothed) path
struct Sample { Vector3 p; float dist; };

// Catmull-Rom through the control points (closed when loop)
void smoothPath(const std::vector<Vector3>& in, bool loop, int segs, std::vector<Vector3>& out) {
    out.clear();
    const int n = (int)in.size();
    if (n < 3 || segs < 2) { out = in; return; }
    const int last = loop ? n : n - 1;
    auto at = [&](int i) -> const Vector3& {
        if (loop) return in[((i % n) + n) % n];
        return in[std::max(0, std::min(n - 1, i))];
    };
    for (int i = 0; i < last; i++) {
        const Vector3 &p0 = at(i - 1), &p1 = at(i), &p2 = at(i + 1), &p3 = at(i + 2);
        for (int s = 0; s < segs; s++) {
            const float t = (float)s / (float)segs, t2 = t * t, t3 = t2 * t;
            Vector3 r;
            r.x = 0.5f * ((2 * p1.x) + (-p0.x + p2.x) * t + (2 * p0.x - 5 * p1.x + 4 * p2.x - p3.x) * t2 + (-p0.x + 3 * p1.x - 3 * p2.x + p3.x) * t3);
            r.y = 0.5f * ((2 * p1.y) + (-p0.y + p2.y) * t + (2 * p0.y - 5 * p1.y + 4 * p2.y - p3.y) * t2 + (-p0.y + 3 * p1.y - 3 * p2.y + p3.y) * t3);
            r.z = 0.5f * ((2 * p1.z) + (-p0.z + p2.z) * t + (2 * p0.z - 5 * p1.z + 4 * p2.z - p3.z) * t2 + (-p0.z + 3 * p1.z - 3 * p2.z + p3.z) * t3);
            out.push_back(r);
        }
    }
    if (!loop) out.push_back(in[n - 1]);
}

inline void pushVert(std::vector<float>& o, const Vector3& p, float u, float v, const float* c) {
    o.push_back(p.x); o.push_back(p.y); o.push_back(p.z);
    o.push_back(u);   o.push_back(v);
    o.push_back(c[0]); o.push_back(c[1]); o.push_back(c[2]); o.push_back(c[3]);
}

}  // namespace

// ── scene / prefab attributes ────────────────────────────────────────────────
void applyLineAttrs(Line3D& l, const std::vector<std::pair<std::string, std::string>>& attrs) {
    float f[4];
    bool widthGiven = false, startGiven = false, endGiven = false;
    float width = l.startWidth;
    for (const auto& kv : attrs) {
        const std::string& k = kv.first;
        const std::string& v = kv.second;
        if      (ieq(k, "points"))      parsePoints(v, l.points);
        else if (ieq(k, "width"))       { width = (float)atof(v.c_str()); widthGiven = true; }
        else if (ieq(k, "startWidth"))  { l.startWidth = (float)atof(v.c_str()); startGiven = true; }
        else if (ieq(k, "endWidth"))    { l.endWidth = (float)atof(v.c_str()); endGiven = true; }
        else if (ieq(k, "loop"))        l.loop = truthy(v);
        else if (ieq(k, "worldSpace"))  l.worldSpace = truthy(v);
        else if (ieq(k, "smooth") || ieq(k, "smoothing")) l.smooth = truthy(v);
        else if (ieq(k, "smoothSegments")) l.smoothSegments = std::max(2, std::min(24, atoi(v.c_str())));
        else if (ieq(k, "color"))       { const int n = parseFloats(v, f, 4); if (n >= 3) { for (int i = 0; i < 3; i++) l.color[i] = f[i]; l.color[3] = n >= 4 ? f[3] : 1.f; } }
        else if (ieq(k, "endColor"))    { const int n = parseFloats(v, f, 4); if (n >= 3) { for (int i = 0; i < 3; i++) l.endColor[i] = f[i]; l.endColor[3] = n >= 4 ? f[3] : 1.f; } }
        else if (ieq(k, "gradient"))    l.gradient = truthy(v);
        else if (ieq(k, "texture"))     { strncpy(l.texture, v.c_str(), sizeof(l.texture) - 1); l.texture[sizeof(l.texture) - 1] = 0; l.texResolved = false; l.texId = 0; }
        else if (ieq(k, "textureMode")) l.textureMode = ieq(v, "tile") ? Line3D::TexTile : Line3D::TexStretch;
        else if (ieq(k, "uvScale"))     { if (parseFloats(v, f, 2) == 2) { l.uvScale[0] = f[0]; l.uvScale[1] = f[1]; } }
        else if (ieq(k, "uvOffset"))    { if (parseFloats(v, f, 2) == 2) { l.uvOffset[0] = f[0]; l.uvOffset[1] = f[1]; } }
        else if (ieq(k, "alignment"))   l.alignment = ieq(v, "transform") ? Line3D::AlignTransform : Line3D::AlignView;
        else if (ieq(k, "capMode"))     l.capMode = ieq(v, "round") ? Line3D::CapRound : Line3D::CapOpen;
        else if (ieq(k, "joinMode"))    l.joinMode = ieq(v, "bevel") ? Line3D::JoinBevel : Line3D::JoinMiter;
        else if (ieq(k, "additive"))    l.additive = truthy(v);
        else if (ieq(k, "depthTest"))   l.depthTest = truthy(v);
        else if (ieq(k, "depthWrite"))  l.depthWrite = truthy(v);
        else if (ieq(k, "renderQueue")) l.renderQueue = atoi(v.c_str());
        else if (ieq(k, "castShadows")) l.castShadows = truthy(v);
        else if (ieq(k, "visible"))     l.visible = truthy(v);
    }
    if (widthGiven) { if (!startGiven) l.startWidth = width; if (!endGiven) l.endWidth = width; }   // width = both ends unless they are given
}

// ── ribbon geometry ───────────────────────────────────────────────────────────
// `world` = the control points already in world space. Output: a triangle list of 9-float vertices (x y z u v r g b a).
void buildLineRibbon(const Line3D& l, const std::vector<Vector3>& world, const Vector3& nodeUp, const Vector3& camPos, std::vector<float>& out) {
    out.clear();
    std::vector<Vector3> path;
    if (l.smooth) smoothPath(world, l.loop, l.smoothSegments, path); else path = world;
    bool closed = l.loop && path.size() >= 3;
    // a closed path ends on its first point again, so the last segment is a real segment
    if (closed) path.push_back(path[0]);
    const int n = (int)path.size();
    if (n < 2) return;

    std::vector<float> dist(n, 0.f);
    for (int i = 1; i < n; i++) dist[i] = dist[i - 1] + len(sub(path[i], path[i - 1]));
    const float total = std::max(dist[n - 1], 1e-5f);

    // direction of each segment, then a side vector per segment (the plane the ribbon lies in)
    std::vector<Vector3> segDir(n - 1), segSide(n - 1);
    for (int i = 0; i < n - 1; i++) {
        segDir[i] = norm(sub(path[i + 1], path[i]), Vector3(0, 0, -1));
        const Vector3 mid = mul(add(path[i], path[i + 1]), 0.5f);
        Vector3 ref = l.alignment == Line3D::AlignTransform ? nodeUp : sub(camPos, mid);
        Vector3 s = cross(segDir[i], ref);
        if (len(s) < 1e-5f) s = cross(segDir[i], fabsf(segDir[i].y) < 0.9f ? Vector3(0, 1, 0) : Vector3(1, 0, 0));   // looking straight along the line
        segSide[i] = norm(s, Vector3(1, 0, 0));
    }

    const float miterFloor = l.joinMode == Line3D::JoinBevel ? 1.0f : 0.35f;      // bevel: the corner never grows wider than the line
    std::vector<Vector3> left(n), right(n);
    std::vector<float> us(n);
    std::vector<float> col(n * 4);
    for (int i = 0; i < n; i++) {
        const float t = dist[i] / total;
        const float w = (l.startWidth + (l.endWidth - l.startWidth) * t) * 0.5f;
        Vector3 side;
        float scale = 1.f;
        const bool first = (i == 0), last = (i == n - 1);
        if (first && last) { side = segSide[0]; }
        else if (first)    { side = closed ? norm(add(segSide[n - 2], segSide[0]), segSide[0]) : segSide[0]; }
        else if (last)     { side = closed ? norm(add(segSide[n - 2], segSide[0]), segSide[n - 2]) : segSide[n - 2]; }
        else               { side = norm(add(segSide[i - 1], segSide[i]), segSide[i]); }
        if (!(first && !closed) && !(last && !closed)) {
            const Vector3& sn = last ? segSide[0] : segSide[i];
            const float d = dot(side, sn);
            scale = 1.f / std::max(d, miterFloor);
        }
        left[i]  = add(path[i], mul(side,  w * scale));
        right[i] = add(path[i], mul(side, -w * scale));
        us[i] = (l.textureMode == Line3D::TexTile) ? dist[i] * l.uvScale[0] + l.uvOffset[0] : t * l.uvScale[0] + l.uvOffset[0];
        for (int c = 0; c < 4; c++) col[i * 4 + c] = l.gradient ? l.color[c] + (l.endColor[c] - l.color[c]) * t : l.color[c];
    }
    const float vL = 0.f * l.uvScale[1] + l.uvOffset[1], vR = 1.f * l.uvScale[1] + l.uvOffset[1];

    out.reserve((size_t)(n - 1) * 6 * 9 + 2 * 6 * 3 * 9);
    for (int i = 0; i < n - 1; i++) {
        const float* c0 = &col[i * 4];
        const float* c1 = &col[(i + 1) * 4];
        pushVert(out, left[i],      us[i],     vL, c0);
        pushVert(out, right[i],     us[i],     vR, c0);
        pushVert(out, left[i + 1],  us[i + 1], vL, c1);
        pushVert(out, right[i],     us[i],     vR, c0);
        pushVert(out, right[i + 1], us[i + 1], vR, c1);
        pushVert(out, left[i + 1],  us[i + 1], vL, c1);
    }

    // round caps: a half disc fanned over each open end
    if (l.capMode == Line3D::CapRound && !closed) {
        const int kSeg = 6;
        for (int end = 0; end < 2; end++) {
            const int i = end == 0 ? 0 : n - 1;
            const Vector3 dirOut = end == 0 ? mul(segDir[0], -1.f) : segDir[n - 2];
            const Vector3 c = path[i];
            const Vector3 sideV = sub(left[i], c);                          // half width along the side vector
            const float hw = len(sideV);
            const Vector3 sd = norm(sideV, Vector3(1, 0, 0));
            const float* cc = &col[i * 4];
            const float u = us[i];
            Vector3 prev = add(c, mul(sd, hw));
            for (int s = 1; s <= kSeg; s++) {
                const float a = 3.14159265f * (float)s / (float)kSeg;
                const Vector3 cur = add(c, add(mul(sd, hw * cosf(a)), mul(dirOut, hw * sinf(a))));
                pushVert(out, c,    u, 0.5f * (vL + vR), cc);
                pushVert(out, prev, u, vL, cc);
                pushVert(out, cur,  u, vR, cc);
                prev = cur;
            }
        }
    }
}

// ── the draw pass (called from render(), before API_endDraw) ─────────────────────────────────────────────
void drawLines(const float* VP, float alpha, const Vector3& camPos) {
    struct Item { Line3D* l; float d2; };
    static std::vector<Item> items;
    items.clear();
    for (int i = 0; i < gNodeCount; i++) {
        Line3D* l = as<Line3D>(gNodes[i]);
        if (!l || !l->visible || l->inactive || l->points.size() < 2) continue;
        const Vector3 p = renderWorldPos(l, alpha);
        const float dx = p.x - camPos.x, dy = p.y - camPos.y, dz = p.z - camPos.z;
        items.push_back({l, dx * dx + dy * dy + dz * dz});
    }
    if (items.empty()) return;
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.l->renderQueue != b.l->renderQueue) return a.l->renderQueue < b.l->renderQueue;
        return a.d2 > b.d2;                                                   // far to near
    });

    static std::vector<Vector3> world;
    static std::vector<float> verts;
    for (const Item& it : items) {
        Line3D* l = it.l;
        world.clear();
        Vector3 up(0, 1, 0);
        if (l->worldSpace) {
            world = l->points;
        } else {
            float M[16];
            const Vector3 wp = renderWorldPos(l, alpha);
            nodeModelMatrix(l, wp, renderWorldRot(l, alpha).y, M);
            for (const Vector3& p : l->points)
                world.push_back(Vector3(M[0] * p.x + M[4] * p.y + M[8]  * p.z + M[12],
                                        M[1] * p.x + M[5] * p.y + M[9]  * p.z + M[13],
                                        M[2] * p.x + M[6] * p.y + M[10] * p.z + M[14]));
            up = norm(Vector3(M[4], M[5], M[6]), Vector3(0, 1, 0));
        }
        buildLineRibbon(*l, world, up, camPos, verts);
        if (verts.empty()) continue;
        if (!l->texResolved) {                                                // the texture is loaded on the GL thread, at the first draw
            l->texResolved = true;
            l->texId = l->texture[0] ? (unsigned int)API_loadTexture(l->texture) : 0u;
        }
        LineDrawParams p;
        p.depthTest = l->depthTest;
        p.depthWrite = l->depthWrite;
        p.additive = l->additive;
        p.texture = l->texId;
        API_drawLineTriangles(verts.data(), (int)(verts.size() / 9), p, VP);
    }
}

}  // namespace TDWorld
