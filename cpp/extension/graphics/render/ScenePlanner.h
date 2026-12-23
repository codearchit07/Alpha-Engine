// extension/graphics/render/ScenePlanner.h — turns a PreparedScene (Stage 7) into a RenderPlan: ordered passes of draw descriptions (Stage 8).
// Passes: Shadow (casters in the light frustum), Opaque, Alpha (alpha-tested/blended, back to front) and a Ui marker. Skinned draws carry their
// bone-palette offset. A RenderPlan is made of VALUES ONLY (handles, indices, matrices, copied palettes): no pointer into the scene store, the
// snapshot, the batch set or the mesh store, so later scene mutation, mesh destruction or a re-bake cannot change or invalidate it.
// The plan is CPU-side vocabulary. Turning it into FramePlan commands needs backend resources for meshes and materials (see PlanLowering.h).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "extension/graphics/render/RenderGraph.h"
#include "extension/graphics/scene/SceneCollector.h"

namespace gfx { namespace render {

enum class DrawSource : uint8_t { Chunk, Dynamic };

struct PlannedDraw {
    DrawSource source = DrawSource::Chunk;
    uint32_t index = 0;               // Chunk: index into the StaticBatchSet; Dynamic: index into PreparedScene::dynamics
    uint32_t part = 0;                // Dynamic: mesh part index (0 for chunks)
    MeshHandle mesh;                  // Dynamic only
    TextureHandle texture;            // material key (null = untextured)
    bool lod = false;                 // Chunk: draw the LOD copy
    bool alphaTest = false;           // the material needs alpha handling
    bool skinned = false;
    int32_t paletteOffset = -1;       // vec4 index into RenderPlan::palette (skinned only)
    uint32_t paletteVecs = 0;
    int32_t transform = -1;           // index into RenderPlan::transforms (Dynamic only; chunks are baked in world space)
    uint32_t firstVertex = 0, vertexCount = 0;   // non-indexed triangle list range
    uint64_t sortKey = 0;             // increasing sortKey = execution order inside the pass
};
struct PlannedPass { PassPhase phase = PassPhase::Opaque; uint32_t firstDraw = 0, drawCount = 0; };
struct PlanTransform { float model[16] = {}; };

struct PlanStats {
    uint32_t shadowDraws = 0, opaqueDraws = 0, alphaDraws = 0;
    uint32_t staleMesh = 0, badChunk = 0, emptyParts = 0, overCap = 0, shadowCulled = 0, shadowDistanceCulled = 0, skinnedDraws = 0;
    bool rejectedConfig = false, rejectedCamera = false;
};
struct RenderPlan {
    uint64_t snapshotVersion = 0;
    std::vector<PlannedPass> passes;       // execution order from the render graph; disabled/empty passes are absent (Ui is always present)
    std::vector<PlannedDraw> draws;        // passes[i] owns draws[firstDraw, firstDraw + drawCount)
    std::vector<PlanTransform> transforms;
    std::vector<float> palette;            // copy of PreparedScene::palette
    PlanStats stats;
    GraphCompile graph;
    const PlannedPass* pass(PassPhase p) const { for (const PlannedPass& x : passes) if (x.phase == p) return &x; return nullptr; }
};

struct PlannerConfig {
    bool shadows = true;
    float lightViewProj[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};   // column-major light view-projection (frustum source)
    float shadowMaxDistance = 0.f;         // m from the camera; 0 = unlimited
    bool uiPass = true;
    uint32_t maxDraws = 65536;             // total over all passes
};

// ---- ordering keys (documented in docs/GraphicsRender_8.md): bit 63..62 phase, 61 dynamic, 60 skinned, 59..40 texture index, 39..0 tie-breaker
inline uint64_t makeKey(uint32_t phase, bool dynamic, bool skinned, const TextureHandle& tex, uint64_t tie) {
    return (uint64_t(phase) << 62) | (uint64_t(dynamic) << 61) | (uint64_t(skinned) << 60) | (uint64_t(tex.valid() ? tex.index() + 1u : 0u) & 0xFFFFFu) << 40 | (tie & 0xFFFFFFFFFFull);
}

namespace detail {
struct Cand { PlannedDraw d; float dist2 = 0; };
inline bool materialAlpha(const scene::MaterialDesc* m) { return m && m->texture.valid() ? (m->alphaCut > 0.f || !m->opaqueTexture) : (m && m->alphaCut > 0.f); }
inline float colLen(const float* m, int c) { return std::sqrt(m[c * 4] * m[c * 4] + m[c * 4 + 1] * m[c * 4 + 1] + m[c * 4 + 2] * m[c * 4 + 2]); }
// conservative world sphere of a dynamic item: AABB centre through the model matrix, half diagonal times the largest axis scale, + 0.2 m
inline void itemSphere(const scene::MeshRecord& mr, const float* M, float& cx, float& cy, float& cz, float& r) {
    const float lx = (mr.aabbMin[0] + mr.aabbMax[0]) * .5f, ly = (mr.aabbMin[1] + mr.aabbMax[1]) * .5f, lz = (mr.aabbMin[2] + mr.aabbMax[2]) * .5f;
    cx = M[0] * lx + M[4] * ly + M[8] * lz + M[12]; cy = M[1] * lx + M[5] * ly + M[9] * lz + M[13]; cz = M[2] * lx + M[6] * ly + M[10] * lz + M[14];
    const float ex = mr.aabbMax[0] - mr.aabbMin[0], ey = mr.aabbMax[1] - mr.aabbMin[1], ez = mr.aabbMax[2] - mr.aabbMin[2];
    float s = colLen(M, 0); const float s1 = colLen(M, 1), s2 = colLen(M, 2); if (s1 > s) s = s1; if (s2 > s) s = s2;
    r = std::sqrt(ex * ex + ey * ey + ez * ez) * 0.5f * s + 0.2f;
}
}  // namespace detail

inline bool planScene(const scene::PreparedScene& ps, const scene::StaticBatchSet& batches, const scene::MeshStore& meshes, const scene::CameraDesc& cam, const PlannerConfig& cfg, RenderPlan& out) {
    out = RenderPlan(); out.snapshotVersion = ps.snapshotVersion;
    if (!scene::allFinite(cam.position, 3)) { out.stats.rejectedCamera = true; return false; }
    if (!scene::allFinite(&cfg.shadowMaxDistance, 1) || cfg.shadowMaxDistance < 0.f || (cfg.shadows && !scene::allFinite(cfg.lightViewProj, 16))) { out.stats.rejectedConfig = true; return false; }
    using detail::Cand;
    std::vector<Cand> shadow, opaque, alpha;
    uint32_t total = 0;
    auto room = [&]() { if (total >= cfg.maxDraws) { ++out.stats.overCap; return false; } ++total; return true; };
    auto d2 = [&](float x, float y, float z) { const float dx = x - cam.position[0], dy = y - cam.position[1], dz = z - cam.position[2]; return dx * dx + dy * dy + dz * dz; };
    // ---- camera-visible static chunks (cull order is kept: nearest first when the cull settings ask for it)
    for (const scene::VisibleChunk& vc : ps.chunks) {
        if (vc.index >= batches.batches.size()) { ++out.stats.badChunk; continue; }
        const scene::StaticBatch& b = batches.batches[vc.index];
        const bool lod = vc.useLod && !b.lodVertices.empty();
        const uint32_t n = uint32_t(lod ? b.lodVertices.size() : b.vertices.size()); if (n < 3) continue;
        if (!room()) continue;
        Cand c; c.d.source = DrawSource::Chunk; c.d.index = vc.index; c.d.texture = b.texture; c.d.lod = lod; c.d.alphaTest = b.alpha; c.d.vertexCount = n - n % 3;
        c.dist2 = d2(b.cx, b.cy, b.cz);
        (b.alpha ? alpha : opaque).push_back(c);
    }
    // ---- dynamic items: one draw per mesh part
    out.transforms.reserve(ps.dynamics.size());
    std::vector<int32_t> tIndex(ps.dynamics.size(), -1);
    for (uint32_t i = 0; i < uint32_t(ps.dynamics.size()); ++i) {
        const scene::DynamicItem& it = ps.dynamics[i];
        const scene::MeshRecord* mr = meshes.get(it.mesh);
        if (!mr) { ++out.stats.staleMesh; continue; }
        float cx, cy, cz, r; detail::itemSphere(*mr, it.model, cx, cy, cz, r);
        const float dd = d2(cx, cy, cz);
        for (uint32_t pi = 0; pi < uint32_t(mr->parts.size()); ++pi) {
            const scene::MeshPartDesc& pt = mr->parts[pi];
            const uint32_t n = uint32_t(pt.count) - uint32_t(pt.count) % 3; if (n == 0) { ++out.stats.emptyParts; continue; }
            const scene::MaterialDesc* mat = (pt.material >= 0 && size_t(pt.material) < mr->materials.size()) ? &mr->materials[size_t(pt.material)] : nullptr;
            Cand c; c.d.source = DrawSource::Dynamic; c.d.index = i; c.d.part = pi; c.d.mesh = it.mesh; c.d.texture = mat ? mat->texture : TextureHandle();
            c.d.alphaTest = detail::materialAlpha(mat); c.d.firstVertex = uint32_t(pt.start); c.d.vertexCount = n;
            c.d.skinned = it.paletteOffset >= 0; c.d.paletteOffset = it.paletteOffset; c.d.paletteVecs = it.paletteVecs; c.dist2 = dd;
            if (!room()) continue;
            if (tIndex[i] < 0) { tIndex[i] = int32_t(out.transforms.size()); PlanTransform t; std::memcpy(t.model, it.model, 64); out.transforms.push_back(t); }
            c.d.transform = tIndex[i];
            (c.d.alphaTest ? alpha : opaque).push_back(c);
        }
    }
    // ---- shadow casters: every baked chunk and every dynamic item that casts and touches the light frustum (independent of camera visibility
    //      for chunks; dynamic items only exist in the PreparedScene when the camera collected them: documented limitation)
    if (cfg.shadows) {
        const scene::Frustum lf = scene::extractFrustum(cfg.lightViewProj);
        for (uint32_t bi = 0; bi < uint32_t(batches.batches.size()); ++bi) {
            const scene::StaticBatch& b = batches.batches[bi];
            const uint32_t n = uint32_t(b.vertices.size()); if (n < 3) continue;
            if (!scene::sphereInFrustum(lf, b.cx, b.cy, b.cz, b.radius)) { ++out.stats.shadowCulled; continue; }
            const float dd = d2(b.cx, b.cy, b.cz);
            if (cfg.shadowMaxDistance > 0.f) { const float lim = cfg.shadowMaxDistance + b.radius; if (dd > lim * lim) { ++out.stats.shadowDistanceCulled; continue; } }
            if (!room()) continue;
            Cand c; c.d.source = DrawSource::Chunk; c.d.index = bi; c.d.texture = b.texture; c.d.alphaTest = b.alpha; c.d.vertexCount = n - n % 3; c.dist2 = dd; shadow.push_back(c);
        }
        for (uint32_t i = 0; i < uint32_t(ps.dynamics.size()); ++i) {
            const scene::DynamicItem& it = ps.dynamics[i]; if (!it.castsShadow) continue;
            const scene::MeshRecord* mr = meshes.get(it.mesh); if (!mr) continue;      // already counted as staleMesh above
            float cx, cy, cz, r; detail::itemSphere(*mr, it.model, cx, cy, cz, r);
            if (!scene::sphereInFrustum(lf, cx, cy, cz, r)) { ++out.stats.shadowCulled; continue; }
            const float dd = d2(cx, cy, cz);
            if (cfg.shadowMaxDistance > 0.f) { const float lim = cfg.shadowMaxDistance + r; if (dd > lim * lim) { ++out.stats.shadowDistanceCulled; continue; } }
            for (uint32_t pi = 0; pi < uint32_t(mr->parts.size()); ++pi) {
                const scene::MeshPartDesc& pt = mr->parts[pi]; const uint32_t n = uint32_t(pt.count) - uint32_t(pt.count) % 3; if (n == 0) continue;
                const scene::MaterialDesc* mat = (pt.material >= 0 && size_t(pt.material) < mr->materials.size()) ? &mr->materials[size_t(pt.material)] : nullptr;
                if (!room()) continue;
                if (tIndex[i] < 0) { tIndex[i] = int32_t(out.transforms.size()); PlanTransform t; std::memcpy(t.model, it.model, 64); out.transforms.push_back(t); }
                Cand c; c.d.source = DrawSource::Dynamic; c.d.index = i; c.d.part = pi; c.d.mesh = it.mesh; c.d.texture = mat ? mat->texture : TextureHandle();
                c.d.alphaTest = detail::materialAlpha(mat); c.d.firstVertex = uint32_t(pt.start); c.d.vertexCount = n; c.d.skinned = it.paletteOffset >= 0;
                c.d.paletteOffset = it.paletteOffset; c.d.paletteVecs = it.paletteVecs; c.d.transform = tIndex[i]; c.dist2 = dd; shadow.push_back(c);
            }
        }
    }
    out.palette = ps.palette;
    // ---- ordering
    auto tieOf = [](const Cand& c) { return (uint64_t(c.d.index) << 16) | (c.d.part & 0xFFFFu); };
    // Opaque: chunks keep cull order (their key ignores the texture so rank decides), then dynamic parts grouped by skinned / texture / mesh to cut state changes.
    { uint32_t rank = 0; for (Cand& c : opaque) c.d.sortKey = c.d.source == DrawSource::Chunk ? makeKey(1, false, false, TextureHandle(), rank++) : makeKey(1, true, c.d.skinned, c.d.texture, tieOf(c)); }
    std::stable_sort(opaque.begin(), opaque.end(), [](const Cand& a, const Cand& b) { return a.d.sortKey < b.d.sortKey; });
    // Alpha: strictly back to front (largest squared distance first); ties by source/index/part
    std::stable_sort(alpha.begin(), alpha.end(), [](const Cand& a, const Cand& b) {
        if (a.dist2 != b.dist2) return a.dist2 > b.dist2;
        if (a.d.source != b.d.source) return a.d.source < b.d.source;
        return a.d.index != b.d.index ? a.d.index < b.d.index : a.d.part < b.d.part; });
    { uint64_t rank = 0; for (Cand& c : alpha) c.d.sortKey = makeKey(2, c.d.source == DrawSource::Dynamic, c.d.skinned, TextureHandle(), rank++); }
    // Shadow: depth only, so group by skinned / texture (alpha-tested casters need their texture) then by source/index/part
    for (Cand& c : shadow) c.d.sortKey = makeKey(0, c.d.source == DrawSource::Dynamic, c.d.skinned, c.d.texture, tieOf(c));
    std::stable_sort(shadow.begin(), shadow.end(), [](const Cand& a, const Cand& b) { return a.d.sortKey < b.d.sortKey; });
    out.stats.shadowDraws = uint32_t(shadow.size()); out.stats.opaqueDraws = uint32_t(opaque.size()); out.stats.alphaDraws = uint32_t(alpha.size());
    for (const std::vector<Cand>* v : {&shadow, &opaque, &alpha}) for (const Cand& c : *v) if (c.d.skinned) ++out.stats.skinnedDraws;
    // ---- render graph: Shadow -> (Opaque -> Alpha) -> Ui; a pass with no draws is disabled (Ui is a marker and stays when asked for)
    RenderGraph g;
    const GraphResId rShadow = g.addResource(GraphResourceKind::ShadowMap), rColor = g.addResource(GraphResourceKind::SceneColor);
    const GraphPassId pS = g.addPass(PassPhase::Shadow, cfg.shadows && !shadow.empty()), pO = g.addPass(PassPhase::Opaque, !opaque.empty()),
                      pA = g.addPass(PassPhase::Alpha, !alpha.empty()), pU = g.addPass(PassPhase::Ui, cfg.uiPass);
    g.write(pS, rShadow);
    g.read(pO, rShadow, true); g.write(pO, rColor);
    g.read(pA, rShadow, true); g.write(pA, rColor); g.after(pA, pO);
    g.write(pU, rColor); g.after(pU, pO); g.after(pU, pA);
    out.graph = g.compile();
    if (!out.graph.ok()) return false;
    for (uint32_t k = 0; k < out.graph.count; ++k) {
        const GraphPassId id = out.graph.order[k]; PlannedPass pp; pp.phase = g.phase(id); pp.firstDraw = uint32_t(out.draws.size());
        const std::vector<Cand>* src = pp.phase == PassPhase::Shadow ? &shadow : pp.phase == PassPhase::Opaque ? &opaque : pp.phase == PassPhase::Alpha ? &alpha : nullptr;
        if (src) for (const Cand& c : *src) out.draws.push_back(c.d);
        pp.drawCount = uint32_t(out.draws.size()) - pp.firstDraw; out.passes.push_back(pp);
    }
    return true;
}

}}  // namespace gfx::render
