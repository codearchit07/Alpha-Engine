// app/GfxDemoScene.h - the VISUAL DEMO scene for the new graphics module (stages 9.2-9.3). GL-free: it only creates resources and submits plans
// through gfx::IGraphicsService, so tests/gl/test_gfx_demo.cpp runs the very same code against the fake GLES2 on the host.
// Scene (metres, +Y up): a checker ground (world-space vertices), a spinning box, a SKINNED two-bone column that bends, an alpha-tested leaf card
// (both sides), a translucent glass panel (alpha phase), a sun with three shadow cascades, fog, an orbiting camera.
// All look values (colours, biases, exposure, fog ...) are DEMO values chosen here, not engine settings.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include "shared/graphics/FramePlan.h"
#include "shared/graphics/GfxPlanSubmit.h"
#include "shared/graphics/IGraphicsService.h"

namespace gfxdemo {

using Mat = float[16];                                    // column-major, as the contract
inline void ident(float* m) { for (int i = 0; i < 16; ++i) m[i] = (i % 5 == 0) ? 1.f : 0.f; }
inline void mul(const float* a, const float* b, float* o) {   // o = a * b
    float t[16];
    for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) { float v = 0; for (int k = 0; k < 4; ++k) v += a[k * 4 + r] * b[c * 4 + k]; t[c * 4 + r] = v; }
    std::memcpy(o, t, sizeof t);
}
inline void translate(float x, float y, float z, float* m) { ident(m); m[12] = x; m[13] = y; m[14] = z; }
inline void rotateY(float a, float* m) { ident(m); m[0] = std::cos(a); m[2] = -std::sin(a); m[8] = std::sin(a); m[10] = std::cos(a); }
inline void perspective(float fovY, float aspect, float zn, float zf, float* m) {
    const float f = 1.f / std::tan(fovY * 0.5f); std::memset(m, 0, 64);
    m[0] = f / aspect; m[5] = f; m[10] = (zf + zn) / (zn - zf); m[11] = -1.f; m[14] = 2.f * zf * zn / (zn - zf);
}
inline void ortho(float l, float r, float b, float t, float n, float f, float* m) {
    ident(m); m[0] = 2.f / (r - l); m[5] = 2.f / (t - b); m[10] = -2.f / (f - n); m[12] = -(r + l) / (r - l); m[13] = -(t + b) / (t - b); m[14] = -(f + n) / (f - n);
}
inline void norm3(float* v) { const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); if (l > 0) { v[0] /= l; v[1] /= l; v[2] /= l; } }
inline void lookAt(const float* eye, const float* c, const float* up, float* m) {
    float f[3] = {c[0] - eye[0], c[1] - eye[1], c[2] - eye[2]}; norm3(f);
    float s[3] = {f[1] * up[2] - f[2] * up[1], f[2] * up[0] - f[0] * up[2], f[0] * up[1] - f[1] * up[0]}; norm3(s);
    const float u[3] = {s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2], s[0] * f[1] - s[1] * f[0]};
    ident(m);
    m[0] = s[0]; m[4] = s[1]; m[8] = s[2]; m[1] = u[0]; m[5] = u[1]; m[9] = u[2]; m[2] = -f[0]; m[6] = -f[1]; m[10] = -f[2];
    m[12] = -(s[0] * eye[0] + s[1] * eye[1] + s[2] * eye[2]); m[13] = -(u[0] * eye[0] + u[1] * eye[1] + u[2] * eye[2]); m[14] = (f[0] * eye[0] + f[1] * eye[1] + f[2] * eye[2]);
}
inline void apply(const float* m, const float* p, float* o) {   // point (w = 1) -> clip
    for (int r = 0; r < 4; ++r) o[r] = m[0 * 4 + r] * p[0] + m[1 * 4 + r] * p[1] + m[2 * 4 + r] * p[2] + m[3 * 4 + r];
}

// ---------------------------------------------------------------- meshes (non-indexed triangle lists)
struct Mesh { std::vector<float> v; uint32_t floatsPerVertex = 8; uint32_t vertexCount() const { return uint32_t(v.size() / floatsPerVertex); } };
struct Vtx { float p[3], n[3], uv[2]; float j[4] = {0, 0, 0, 0}, w[4] = {0, 0, 0, 0}; };
inline void emit(Mesh& m, const Vtx& a) {
    m.v.insert(m.v.end(), {a.p[0], a.p[1], a.p[2], a.n[0], a.n[1], a.n[2], a.uv[0], a.uv[1]});
    if (m.floatsPerVertex == 16) m.v.insert(m.v.end(), {a.j[0], a.j[1], a.j[2], a.j[3], a.w[0], a.w[1], a.w[2], a.w[3]});
}
// A quad p0 p1 p2 p3 seen counter-clockwise from the side `n` points to. `skin(y)` (optional) fills joints/weights from the height.
template <class SkinFn>
inline void quad(Mesh& m, const float* p0, const float* p1, const float* p2, const float* p3, const float* n, SkinFn skin) {
    const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}}; const float* P[4] = {p0, p1, p2, p3};
    Vtx v[4];
    for (int i = 0; i < 4; ++i) { std::memcpy(v[i].p, P[i], 12); std::memcpy(v[i].n, n, 12); std::memcpy(v[i].uv, uv[i], 8); skin(v[i]); }
    emit(m, v[0]); emit(m, v[1]); emit(m, v[2]); emit(m, v[0]); emit(m, v[2]); emit(m, v[3]);
}
struct NoSkin { void operator()(Vtx&) const {} };

inline Mesh makeGround() {
    Mesh m; const float h = 20.f, n[3] = {0, 1, 0}; const float a[3] = {-h, 0, -h}, b[3] = {-h, 0, h}, c[3] = {h, 0, h}, d[3] = {h, 0, -h};
    quad(m, a, b, c, d, n, NoSkin());
    for (size_t i = 6; i-- > 0;) { m.v[i * 8 + 6] *= 10.f; m.v[i * 8 + 7] *= 10.f; }         // repeat the checker 10 x 10
    return m;
}
// a vertical box face: centre c, outward horizontal normal n, half width hw, from y0 to y1
template <class SkinFn> inline void sideFace(Mesh& m, const float* c, const float* n, float hw, float y0, float y1, SkinFn skin) {
    const float up[3] = {0, 1, 0}, tx[3] = {up[1] * n[2] - up[2] * n[1], up[2] * n[0] - up[0] * n[2], up[0] * n[1] - up[1] * n[0]};   // up x n
    const float p0[3] = {c[0] - tx[0] * hw, y0, c[2] - tx[2] * hw}, p1[3] = {c[0] + tx[0] * hw, y0, c[2] + tx[2] * hw};
    const float p2[3] = {p1[0], y1, p1[2]}, p3[3] = {p0[0], y1, p0[2]};
    quad(m, p0, p1, p2, p3, n, skin);
}
inline Mesh makeWireBox(float cx, float cy, float cz, float h) {                                   // stage 9.6: the 12 edges of an axis-aligned box as 24 Pos3 vertices (GL_LINES), world space
    Mesh m; m.floatsPerVertex = 3;
    const float c[8][3] = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}};
    static const int e[12][2] = {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},{0,4},{1,5},{2,6},{3,7}};
    for (const auto& ed : e) for (int k = 0; k < 2; ++k) { const float* p = c[ed[k]]; m.v.push_back(cx + h * p[0]); m.v.push_back(cy + h * p[1]); m.v.push_back(cz + h * p[2]); }
    return m;
}
inline Mesh makeBox(float h) {                                                                    // centred cube, half size h
    Mesh m; const float N[4][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
    for (auto& n : N) { const float c[3] = {n[0] * h, 0, n[2] * h}; sideFace(m, c, n, h, -h, h, NoSkin()); }
    const float top[3] = {0, 1, 0}, bot[3] = {0, -1, 0};
    { const float a[3] = {-h, h, h}, b[3] = {h, h, h}, c[3] = {h, h, -h}, d[3] = {-h, h, -h}; quad(m, a, b, c, d, top, NoSkin()); }
    { const float a[3] = {-h, -h, -h}, b[3] = {h, -h, -h}, c[3] = {h, -h, h}, d[3] = {-h, -h, h}; quad(m, a, b, c, d, bot, NoSkin()); }
    return m;
}
// two-bone column, 2 m high, 4 segments: bone 0 at the base, bone 1 at y = 1. Weights blend between y = 0.5 and y = 1.5.
inline Mesh makeColumn() {
    Mesh m; m.floatsPerVertex = 16; const float hw = 0.25f;
    auto skin = [](Vtx& v) { const float w1 = std::fmin(1.f, std::fmax(0.f, (v.p[1] - 0.5f) / 1.0f)); v.j[0] = 0; v.j[1] = 1; v.w[0] = 1.f - w1; v.w[1] = w1; };
    const float N[4][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int s = 0; s < 4; ++s) for (auto& n : N) { const float c[3] = {n[0] * hw, 0, n[2] * hw}; sideFace(m, c, n, hw, 0.5f * float(s), 0.5f * float(s + 1), skin); }
    const float top[3] = {0, 1, 0}; const float a[3] = {-hw, 2, hw}, b[3] = {hw, 2, hw}, c[3] = {hw, 2, -hw}, d[3] = {-hw, 2, -hw}; quad(m, a, b, c, d, top, skin);
    return m;
}
inline Mesh makeCard(float w, float h, bool back) {                                               // upright card on the XY plane, base on y = 0
    Mesh m; const float x = w * 0.5f;
    if (!back) { const float n[3] = {0, 0, 1}, a[3] = {-x, 0, 0}, b[3] = {x, 0, 0}, c[3] = {x, h, 0}, d[3] = {-x, h, 0}; quad(m, a, b, c, d, n, NoSkin()); }
    else       { const float n[3] = {0, 0, -1}, a[3] = {x, 0, 0}, b[3] = {-x, 0, 0}, c[3] = {-x, h, 0}, d[3] = {x, h, 0}; quad(m, a, b, c, d, n, NoSkin()); }
    return m;
}

// Inside-out UV sphere of radius 1 (18 stacks x 36 slices, 6 vertices per quad): the same dome the legacy renderer builds (RenderInit.cpp).
// Only the positions matter to the sky shader (they are the view directions); normals and uv stay 0.
inline Mesh makeDome() {
    Mesh m; const int stacks = 18, slices = 36; const float pi = 3.14159265f;
    for (int st = 0; st < stacks; ++st) {
        const float phi0 = pi * float(st) / stacks - pi / 2.f, phi1 = pi * float(st + 1) / stacks - pi / 2.f;
        for (int sl = 0; sl < slices; ++sl) {
            const float th0 = 2.f * pi * float(sl) / slices, th1 = 2.f * pi * float(sl + 1) / slices;
            const float pts[4][3] = {{std::cos(phi0) * std::cos(th0), std::sin(phi0), std::cos(phi0) * std::sin(th0)}, {std::cos(phi0) * std::cos(th1), std::sin(phi0), std::cos(phi0) * std::sin(th1)},
                                     {std::cos(phi1) * std::cos(th1), std::sin(phi1), std::cos(phi1) * std::sin(th1)}, {std::cos(phi1) * std::cos(th0), std::sin(phi1), std::cos(phi1) * std::sin(th0)}};
            const int ord[6] = {1, 0, 3, 1, 3, 2};                                                     // flipped winding: seen from inside
            for (int i = 0; i < 6; ++i) { Vtx v; for (int k = 0; k < 3; ++k) { v.p[k] = pts[ord[i]][k]; v.n[k] = 0.f; } v.uv[0] = v.uv[1] = 0.f; emit(m, v); }
        }
    }
    return m;
}

// Triangles given directly in clip space (x,y pairs): with an identity view-projection the sky vertex shader puts them on the far plane. Sky A/B probes.
inline Mesh makeClipTris(const float* xy, int nTri) {
    Mesh m;
    for (int i = 0; i < nTri * 3; ++i) { Vtx v; v.p[0] = xy[i * 2]; v.p[1] = xy[i * 2 + 1]; v.p[2] = 0.f; v.n[0] = v.n[1] = v.n[2] = 0.f; v.uv[0] = v.uv[1] = 0.f; emit(m, v); }
    return m;
}

// ---------------------------------------------------------------- the scene
struct FrameReport { uint32_t shadowDraws = 0, sceneDraws = 0, skyDraws = 0; bool ok = false; };

class Scene {
public:
    // after the instance's onSurfaceCreated(); every resource is "retained", so a context loss recreates them without the host's help
    bool createResources(gfx::IGraphicsService& g) {
        auto geo = [&](const Mesh& m) {
            gfx::GeometryDesc d; d.vertexCount = m.vertexCount(); d.policy = gfx::GeometryPolicy::retained();
            d.layout = m.floatsPerVertex == 16 ? gfx::GeometryLayout::PosNormalUv8Skin8 : m.floatsPerVertex == 3 ? gfx::GeometryLayout::Pos3 : gfx::GeometryLayout::PosNormalUv8;
            gfx::GeometryBlock b; b.data = m.v.data(); b.vertexCount = d.vertexCount; b.layout = d.layout;
            return g.createGeometry(d, &b).handle; };
        ground_ = geo(makeGround()); box_ = geo(makeBox(0.5f)); column_ = geo(makeColumn()); wireBox_ = geo(makeWireBox(-2.f, 0.5f, 0.f, 0.6f));
        leafFront_ = geo(makeCard(1.2f, 1.2f, false)); leafBack_ = geo(makeCard(1.2f, 1.2f, true));
        glassFront_ = geo(makeCard(1.0f, 1.0f, false)); glassBack_ = geo(makeCard(1.0f, 1.0f, true));
        { const Mesh dome = makeDome(); domeVerts_ = dome.vertexCount(); dome_ = geo(dome); }
        { static const float kQuad[12] = {-1.f, -1.f, 1.f, -1.f, 1.f, 1.f, -1.f, -1.f, 1.f, 1.f, -1.f, 1.f}; static const float kTiny[6] = {-0.1f, 0.6f, 0.1f, 0.6f, 0.0f, 0.8f};
          quad_ = geo(makeClipTris(kQuad, 2)); tiny_ = geo(makeClipTris(kTiny, 1)); }
        auto tex = [&](const std::vector<uint8_t>& px, uint32_t w, uint32_t h, bool mips, bool repeat = false) {
            gfx::TextureDesc d; d.width = w; d.height = h; d.mipmaps = mips; d.wrapRepeat = repeat; d.policy = gfx::RecreatePolicy::retained();
            gfx::PixelBlock b; b.data = px.data(); b.width = w; b.height = h; return g.createTexture(d, &b).handle; };
        std::vector<uint8_t> checker(64 * 64 * 4), leaf(32 * 32 * 4), glass(2 * 2 * 4), sky(128 * 64 * 4);
        for (int y = 0; y < 64; ++y) for (int x = 0; x < 64; ++x) {
            const bool a = ((x / 8) + (y / 8)) % 2 == 0; uint8_t* p = &checker[size_t(y * 64 + x) * 4];
            p[0] = a ? 170 : 85; p[1] = a ? 185 : 115; p[2] = a ? 150 : 70; p[3] = 255; }       // mid-dark greens: bright albedo + sun + ambient saturates to white
        for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
            const float dx = float(x) - 15.5f, dy = float(y) - 15.5f, r = std::sqrt(dx * dx + dy * dy); uint8_t* p = &leaf[size_t(y * 32 + x) * 4];
            p[0] = uint8_t(40 + 2 * y); p[1] = uint8_t(120 + 3 * y); p[2] = 40; p[3] = r < 14.5f ? 255 : 0; }              // opaque disc, transparent corners
        for (int i = 0; i < 4; ++i) { glass[size_t(i) * 4] = 90; glass[size_t(i) * 4 + 1] = 170; glass[size_t(i) * 4 + 2] = 255; glass[size_t(i) * 4 + 3] = 110; }
        // equirect sky (legacy mapping: u = atan2(z,x)/2pi + .5, v = asin(y)/pi + .5; row 0 = straight down): zenith blue -> pale horizon -> dull ground haze.
        // Constant along u on purpose (no seam where the texture wraps; the texture clamps).
        for (int y = 0; y < 64; ++y) {
            const float v = (float(y) + 0.5f) / 64.f, up = v > 0.5f ? (v - 0.5f) * 2.f : 0.f, dn = v < 0.5f ? (0.5f - v) * 2.f : 0.f;
            const float r = v >= 0.5f ? 0.72f + (0.22f - 0.72f) * std::pow(up, 0.6f) : 0.72f + (0.40f - 0.72f) * dn;
            const float gc = v >= 0.5f ? 0.78f + (0.45f - 0.78f) * std::pow(up, 0.6f) : 0.78f + (0.42f - 0.78f) * dn;
            const float b = v >= 0.5f ? 0.88f + (0.85f - 0.88f) * std::pow(up, 0.6f) : 0.88f + (0.36f - 0.88f) * dn;
            for (int x = 0; x < 128; ++x) { uint8_t* q = &sky[size_t(y * 128 + x) * 4]; q[0] = uint8_t(r * 255.f); q[1] = uint8_t(gc * 255.f); q[2] = uint8_t(b * 255.f); q[3] = 255; }
        }
        skyTex_ = tex(sky, 128, 64, false);
        // the checker repeats: the ground uses uv 0..10 (clamping showed one flat colour); leaf and glass clamp
        checkerTex_ = tex(checker, 64, 64, true, true); leafTex_ = tex(leaf, 32, 32, false); glassTex_ = tex(glass, 2, 2, false);
        return ground_.valid() && box_.valid() && column_.valid() && leafFront_.valid() && leafBack_.valid() && glassFront_.valid() && glassBack_.valid() &&
               wireBox_.valid() && checkerTex_.valid() && leafTex_.valid() && glassTex_.valid() && dome_.valid() && quad_.valid() && tiny_.valid() && skyTex_.valid();
    }

    // Inside beginFrame()/endFrame(): builds this frame's plan and submits it. `t` = seconds since start.
    bool skySun = true;         // false: no procedural sun disc/glow in the sky (the legacy default; the sky shader then skips that branch)
    // Sky A/B probes (app/GfxDemo.cpp): Off = no Sky pass; Full = the dome after the opaque scene (normal); First = the dome before the opaque scene;
    // Tiny = one small triangle (about 0.5% of the screen) after the opaque scene; Last = the dome after the blended glass; Quad = a 2-triangle far-plane quad.
    enum SkyMode { SkyOff = 0, SkyFull, SkyFirst, SkyTiny, SkyLast, SkyQuad };
    int skyMode = SkyFull;
    bool instOn = false;        // stage 9.8: a 5x5 field of instanced boxes (one Inst6 stream, one draw of 25 instances); skipped by name on a device without instancing
    bool postOn = false;        // stage 9.7: post effects (Post pass last): bloom + vignette + light sharpen at full scene scale; off by default (host tests expect the v8 target layout)
    bool wires = true;          // stage 9.6: debug wires drawn last, always on top by the Flat pipeline: a retained wire box around the spinning cube and three transient axis lines
    bool transients = true;     // stage 9.5: a particle burst (additive) and a ribbon (alpha) as transient vertex streams, rebuilt every frame, drawn by the Unlit pipeline
    FrameReport submit(gfx::IGraphicsService& g, float t, uint32_t w, uint32_t h) {
        FrameReport rep;
        // ---- transforms: 0 spinning box, 1 column, 2 leaf, 3 glass
        tr_.assign(4 * 16, 0.f); Mat a, b;
        translate(-2.f, 0.5f, 0.f, a); rotateY(t * 0.6f, b); mul(a, b, &tr_[0]);
        translate(2.f, 0.f, 0.f, &tr_[16]); translate(0.f, 0.f, -2.f, &tr_[32]); translate(0.f, 0.f, 2.5f, &tr_[48]);
        // ---- skinning palette: 2 bones x 3 rows (row-major 3x4: r0 r1 r2). Bone 1 bends around the joint (0,1,0): p' = R (p - j) + j.
        const float th = 0.7f * std::sin(t * 1.6f), c = std::cos(th), s = std::sin(th);
        pal_ = {1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,        c, -s, 0, s,  s, c, 0, 1.f - c,  0, 0, 1, 0};
        // ---- environment
        buildEnv(t, w, h);
        // ---- draws
        casters_.clear(); scene_.clear();
        auto draw = [&](gfx::GeometryHandle gh, gfx::TextureHandle th2, uint32_t verts, int model, uint16_t flags) {
            gfx::SubmittedDraw d; d.geometry = gh; d.texture = th2; d.vertexCount = verts; d.modelIndex = model; d.flags = flags; return d; };
        const uint32_t boxV = 36, colV = makeColumn().vertexCount();
        gfx::SubmittedDraw box = draw(box_, checkerTex_, boxV, 0, 0), col = draw(column_, checkerTex_, colV, 1, gfx::kMatSkinned);
        col.paletteOffset = 0; col.paletteVecs = 6;
        casters_.push_back(box); casters_.push_back(col);
        scene_.push_back(draw(ground_, checkerTex_, 6, -1, 0)); scene_.push_back(box); scene_.push_back(col);
        gfx::SubmittedDraw lf = draw(leafFront_, leafTex_, 6, 2, gfx::kMatAlphaTest), lb = draw(leafBack_, leafTex_, 6, 2, gfx::kMatAlphaTest);
        lf.alphaCut = lb.alphaCut = 0.5f; scene_.push_back(lf); scene_.push_back(lb);
        scene_.push_back(draw(glassFront_, glassTex_, 6, 3, gfx::kMatPhaseAlpha)); scene_.push_back(draw(glassBack_, glassTex_, 6, 3, gfx::kMatPhaseAlpha));
        // sky: one dome draw (no model matrix: the sky's own view-projection is in the env). Order matters: opaque + alpha-tested scene, then the sky
        // (LEQUAL, no depth write: it only fills what is still empty), then the blended glass over it.
        const gfx::GeometryHandle skyGeo = skyMode == SkyTiny ? tiny_ : skyMode == SkyQuad ? quad_ : dome_;
        const uint32_t skyVerts = skyMode == SkyTiny ? 3u : skyMode == SkyQuad ? 6u : domeVerts_;
        sky_.assign(1, draw(skyGeo, skyTex_, skyVerts, -1, 0));
        const uint32_t nAlpha = 2, nOpaque = uint32_t(scene_.size()) - nAlpha;
        const bool withSky = skyMode != SkyOff;                             // not Off only matters during the A/B measurement windows of the demo glue
        passes_.assign((withSky ? 6 : 5) + (transients ? 1 : 0) + (wires ? 1 : 0) + (postOn ? 1 : 0) + (instOn ? 1 : 0), gfx::SubmittedPass());
        for (uint8_t k = 0; k < 3; ++k) { passes_[k].kind = gfx::PassKind::Shadow; passes_[k].cascade = k; passes_[k].draws = casters_.data(); passes_[k].drawCount = uint32_t(casters_.size()); }
        size_t pi = 3;
        const auto addScene = [&](const gfx::SubmittedDraw* d, uint32_t n) { passes_[pi].kind = gfx::PassKind::Scene; passes_[pi].draws = d; passes_[pi].drawCount = n; ++pi; };
        const auto addSky = [&]() { passes_[pi].kind = gfx::PassKind::Sky; passes_[pi].draws = sky_.data(); passes_[pi].drawCount = uint32_t(sky_.size()); ++pi; };
        if (skyMode == SkyFirst) addSky();
        addScene(scene_.data(), nOpaque);
        if (withSky && skyMode != SkyFirst && skyMode != SkyLast) addSky();
        addScene(scene_.data() + nOpaque, nAlpha);
        if (skyMode == SkyLast) addSky();
        streams_.clear(); unlit_.clear(); flat_.clear(); inst_.clear();
        if (transients) {   // after everything else: both are blended and test depth without writing it
            buildTransients(t);
            streams_.push_back(streamBlock(partV_)); streams_.push_back(streamBlock(ribV_));
            gfx::SubmittedDraw pd; pd.stream = 0; pd.vertexCount = uint32_t(partV_.size() / 9); pd.pipeline = uint8_t(gfx::DrawPipeline::Unlit); pd.blend = uint8_t(gfx::DrawBlend::Additive); pd.depth = gfx::kDepthTest;
            gfx::SubmittedDraw rd = pd; rd.stream = 1; rd.vertexCount = uint32_t(ribV_.size() / 9); rd.blend = uint8_t(gfx::DrawBlend::Alpha); rd.texture = glassTex_;
            unlit_.push_back(pd); unlit_.push_back(rd);
            passes_[pi].kind = gfx::PassKind::Scene; passes_[pi].draws = unlit_.data(); passes_[pi].drawCount = 2; ++pi;
        }
        if (instOn) {   // stage 9.8: instanced boxes: 25 records (x y z, scale, sin, cos of the yaw) in one transient stream; the box geometry is the spinning cube's
            instV_.clear();
            for (int ix = 0; ix < 5; ++ix) for (int iz = 0; iz < 5; ++iz) {
                const float sc = 0.45f + 0.1f * float((ix + iz) % 3), yaw = 0.7f * float(ix) + 1.3f * float(iz) + 0.3f * t;
                const float rec[6] = {4.f + 0.9f * float(ix), 0.5f * sc, -4.f + 0.9f * float(iz), sc, std::sin(yaw), std::cos(yaw)};
                instV_.insert(instV_.end(), rec, rec + 6);
            }
            gfx::StreamBlock ib; ib.data = instV_.data(); ib.bytes = uint32_t(instV_.size() * sizeof(float)); ib.layout = gfx::GeometryLayout::Inst6; streams_.push_back(ib);
            gfx::SubmittedDraw id = draw(box_, checkerTex_, boxV, -1, 0); id.instanceStream = int(streams_.size()) - 1; id.instanceCount = 25; inst_.push_back(id);
            passes_[pi].kind = gfx::PassKind::Scene; passes_[pi].draws = inst_.data(); passes_[pi].drawCount = uint32_t(inst_.size()); ++pi;
        }
        if (wires) {   // last: Lines in one colour each, no depth test and no depth write. The wire box is retained geometry; the axes are one transient Pos3 stream, one draw per colour
            static const float kAxes[18] = {0, 0.02f, 0,  1.5f, 0.02f, 0,   0, 0.02f, 0,  0, 1.52f, 0,   0, 0.02f, 0,  0, 0.02f, 1.5f};
            axV_.assign(kAxes, kAxes + 18);
            gfx::StreamBlock ab; ab.data = axV_.data(); ab.bytes = uint32_t(axV_.size() * sizeof(float)); ab.layout = gfx::GeometryLayout::Pos3; streams_.push_back(ab);
            const int axStream = int(streams_.size()) - 1;
            const auto flat = [](float r, float g, float b) { gfx::SubmittedDraw d; d.pipeline = uint8_t(gfx::DrawPipeline::Flat); d.topology = uint8_t(gfx::DrawTopology::Lines); d.depth = 0; d.color[0] = r; d.color[1] = g; d.color[2] = b; d.color[3] = 1.f; return d; };
            gfx::SubmittedDraw wb = flat(1.f, 0.9f, 0.1f); wb.geometry = wireBox_; wb.vertexCount = 24; flat_.push_back(wb);
            const float col[3][3] = {{1, 0.2f, 0.2f}, {0.2f, 1, 0.2f}, {0.3f, 0.5f, 1}};
            for (uint32_t i = 0; i < 3; ++i) { gfx::SubmittedDraw ad = flat(col[i][0], col[i][1], col[i][2]); ad.stream = axStream; ad.firstVertex = 2 * i; ad.vertexCount = 2; flat_.push_back(ad); }
            passes_[pi].kind = gfx::PassKind::Scene; passes_[pi].draws = flat_.data(); passes_[pi].drawCount = uint32_t(flat_.size()); ++pi;
        }
        gfx::PlanSubmission sub; sub.passes = passes_.data(); sub.passCount = uint32_t(passes_.size()); sub.transforms = tr_.data(); sub.transformCount = 4;
        sub.palette = pal_.data(); sub.paletteVecs = 6; sub.env = &env_;
        if (postOn) {
            post_ = gfx::PostEnv(); post_.bloom = 1; post_.bloomIntensity = 0.45f; post_.bloomThreshold = 0.7f; post_.vignette = 0.35f; post_.sharpen = 0.15f; post_.time = t;
            passes_[pi].kind = gfx::PassKind::Post; passes_[pi].draws = nullptr; passes_[pi].drawCount = 0; ++pi;
            sub.post = &post_;
        }
        sub.streams = streams_.empty() ? nullptr : streams_.data(); sub.streamCount = uint32_t(streams_.size());
        rep.shadowDraws = 3 * uint32_t(casters_.size()); rep.sceneDraws = uint32_t(scene_.size() + unlit_.size() + flat_.size() + inst_.size()); rep.skyDraws = withSky ? uint32_t(sky_.size()) : 0u;
        rep.ok = g.submitPlan(sub);
        return rep;
    }
    const gfx::SceneEnv& env() const { return env_; }
    const std::vector<float>& palette() const { return pal_; }
    static float skyR() { return 0.70f; } static float skyG() { return 0.75f; } static float skyB() { return 0.85f; }   // = the legacy default fog colour (LightSystem.h)

private:
    static gfx::StreamBlock streamBlock(const std::vector<float>& v) { gfx::StreamBlock b; b.data = v.data(); b.bytes = uint32_t(v.size() * sizeof(float)); b.layout = gfx::GeometryLayout::PosUvColor9; return b; }
    void buildTransients(float t) {   // vertices are x y z u v r g b a (PosUvColor9)
        partV_.clear(); ribV_.clear();
        auto vtx = [](std::vector<float>& v, float x, float y, float z, float u, float w, float r, float g, float b, float a) { const float e[9] = {x, y, z, u, w, r, g, b, a}; v.insert(v.end(), e, e + 9); };
        for (int i = 0; i < 16; ++i) {   // 16 camera-independent quads orbiting the scene
            const float ph = t * 0.8f + float(i) * 0.3927f, cx = 1.6f * std::cos(ph), cy = 1.2f + 0.5f * std::sin(ph * 2.f), cz = 1.6f * std::sin(ph), h = 0.12f, al = 0.5f + 0.5f * std::sin(ph * 3.f);
            vtx(partV_, cx - h, cy - h, cz, 0, 0, 1.f, 0.7f, 0.3f, al); vtx(partV_, cx + h, cy - h, cz, 1, 0, 1.f, 0.7f, 0.3f, al); vtx(partV_, cx + h, cy + h, cz, 1, 1, 1.f, 0.7f, 0.3f, al);
            vtx(partV_, cx - h, cy - h, cz, 0, 0, 1.f, 0.7f, 0.3f, al); vtx(partV_, cx + h, cy + h, cz, 1, 1, 1.f, 0.7f, 0.3f, al); vtx(partV_, cx - h, cy + h, cz, 0, 1, 1.f, 0.7f, 0.3f, al);
        }
        const int seg = 16; const float w = 0.12f;   // a wavy ribbon of 16 segments behind the scene
        for (int i = 0; i < seg; ++i) {
            const float x0 = -3.f + 6.f * float(i) / float(seg), x1 = -3.f + 6.f * float(i + 1) / float(seg), y0 = 2.2f + 0.3f * std::sin(x0 * 1.5f + t * 2.f), y1 = 2.2f + 0.3f * std::sin(x1 * 1.5f + t * 2.f);
            const float u0 = float(i) / float(seg), u1 = float(i + 1) / float(seg);
            vtx(ribV_, x0, y0 - w, -1.f, u0, 0, 0.4f, 0.8f, 1.f, 0.6f); vtx(ribV_, x1, y1 - w, -1.f, u1, 0, 0.4f, 0.8f, 1.f, 0.6f); vtx(ribV_, x1, y1 + w, -1.f, u1, 1, 0.4f, 0.8f, 1.f, 0.6f);
            vtx(ribV_, x0, y0 - w, -1.f, u0, 0, 0.4f, 0.8f, 1.f, 0.6f); vtx(ribV_, x1, y1 + w, -1.f, u1, 1, 0.4f, 0.8f, 1.f, 0.6f); vtx(ribV_, x0, y0 + w, -1.f, u0, 1, 0.4f, 0.8f, 1.f, 0.6f);
        }
    }
    std::vector<float> partV_, ribV_, axV_, instV_; std::vector<gfx::StreamBlock> streams_; std::vector<gfx::SubmittedDraw> unlit_, flat_, inst_;
    void buildEnv(float t, uint32_t w, uint32_t h) {
        gfx::SceneEnv& e = env_; e = gfx::SceneEnv();
        const float ang = 0.25f * t, eye[3] = {9.f * std::sin(ang), 4.5f, 9.f * std::cos(ang)}, target[3] = {0, 1, 0}, up[3] = {0, 1, 0};
        Mat v, p; lookAt(eye, target, up, v); perspective(1.047f, h ? float(w) / float(h) : 1.f, 0.1f, 100.f, p); mul(p, v, e.viewProj);
        std::memcpy(e.cameraPosition, eye, 12);
        { Mat v0; std::memcpy(v0, v, sizeof v0); v0[12] = v0[13] = v0[14] = 0.f; mul(p, v0, e.sky.viewProj);
          if (skyMode == SkyTiny || skyMode == SkyQuad) for (int i = 0; i < 16; ++i) e.sky.viewProj[i] = (i % 5 == 0) ? 1.f : 0.f; }   // infinitely distant sky: the view without its translation; the clip-space probes use the identity
        e.sky.haze = 0.6f; e.sky.sunSize = skySun ? 0.9995f : 1.0f; e.sky.sunGlow = skySun ? 0.35f : 0.0f;                                      // horizon haze + a procedural sun disc and glow
        e.sunDirection[0] = 0.4f; e.sunDirection[1] = 0.8f; e.sunDirection[2] = 0.45f; norm3(e.sunDirection);
        e.sunColor[0] = 1.0f; e.sunColor[1] = 0.95f; e.sunColor[2] = 0.80f;                  // legacy LightSystem.h defaults for sun colour, ambient (x intensity 0.85), exposure, fog
        e.ambientColor[0] = 0.45f * 0.85f; e.ambientColor[1] = 0.48f * 0.85f; e.ambientColor[2] = 0.58f * 0.85f; e.hemiStrength = 0.3f;
        e.groundTint[0] = 0.25f; e.groundTint[1] = 0.22f; e.groundTint[2] = 0.18f; e.wrap = 0.1f;
        e.exposure = 1.0f; e.invGamma = 1.f / 2.2f; e.fogColor[0] = skyR(); e.fogColor[1] = skyG(); e.fogColor[2] = skyB(); e.fogDensity = 0.008f;
        e.pbr[0] = 0.8f; e.pbr[1] = 0.f; e.pbr[2] = 0.3f;
        // shadows: three ortho cascades around the origin looking along the sun direction
        const float half[3] = {8.f, 20.f, 60.f}, bias[3] = {0.f, 0.f, 0.f}; const uint32_t size[3] = {1024, 1024, 512};
        // bias 0 on purpose (owner request): the earlier 0.0015..0.006 left a visible gap between objects and their shadows
        e.shadow.enabled = 1; e.shadow.range = half[0]; e.shadow.strength = 0.65f; e.shadow.ambient = 0.35f; e.shadow.pcfRadius = 1.0f;
        for (uint32_t k = 0; k < 3; ++k) {
            const float le[3] = {e.sunDirection[0] * 70.f, e.sunDirection[1] * 70.f, e.sunDirection[2] * 70.f}, lc[3] = {0, 0, 0};
            Mat lv, lp; lookAt(le, lc, up, lv); ortho(-half[k], half[k], -half[k], half[k], 1.f, 140.f, lp);
            gfx::ShadowCascadeEnv& c = e.shadow.cascade[k]; mul(lp, lv, c.lightViewProj); c.mapSize = size[k]; c.texel = 1.f / float(size[k]); c.bias = bias[k]; c.active = 1;
        }
    }
    gfx::GeometryHandle ground_, box_, column_, wireBox_, leafFront_, leafBack_, glassFront_, glassBack_, dome_, quad_, tiny_;
    uint32_t domeVerts_ = 0;
    gfx::TextureHandle checkerTex_, leafTex_, glassTex_, skyTex_;
    std::vector<float> tr_, pal_; std::vector<gfx::SubmittedDraw> casters_, scene_, sky_; std::vector<gfx::SubmittedPass> passes_; gfx::SceneEnv env_; gfx::PostEnv post_;
};

}  // namespace gfxdemo
