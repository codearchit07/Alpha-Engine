// extension/graphics/scene/SceneCull.h — culling, LOD selection and visibility ordering (Stage 7). Pure functions over plain data.
// Chunk rules are the legacy ones (render/DrawCalls.cpp): frustum sphere test, draw distance, projected-size test, LOD beyond lodDistance,
// survivors ordered nearest-first in 2 m (squared 16) steps so the order is stable from frame to frame. Squared distances: no sqrt per chunk.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include "extension/graphics/scene/StaticBatcher.h"

namespace gfx { namespace scene {

struct CullSettings {
    float drawDistance = 0.f;      // m; 0 = unlimited
    float lodDistance = 35.f;      // m beyond which the LOD copy is used
    float cullMinAngle = 0.002f;   // rad; a chunk whose sphere subtends less is dropped; 0 = off
    bool sortOpaque = true;
};
struct CullStats { uint32_t seen = 0, culledFrustum = 0, culledDistance = 0, culledSize = 0, visible = 0, lod = 0; };
struct VisibleChunk { uint32_t index = 0; bool useLod = false; float key = 0; };

inline void cullChunks(const StaticBatchSet& set, const Frustum* frustum, const float cam[3], const CullSettings& s, std::vector<VisibleChunk>& out, CullStats& st) {
    out.clear(); st = CullStats();
    for (uint32_t bi = 0; bi < uint32_t(set.batches.size()); ++bi) {
        const StaticBatch& b = set.batches[bi];
        if (b.vertices.empty()) continue;
        ++st.seen;
        if (frustum && !sphereInFrustum(*frustum, b.cx, b.cy, b.cz, b.radius)) { ++st.culledFrustum; continue; }
        const float dx = b.cx - cam[0], dy = b.cy - cam[1], dz = b.cz - cam[2];
        const float cd2 = dx * dx + dy * dy + dz * dz;
        if (s.drawDistance > 0.f) { const float lim = s.drawDistance + b.radius; if (cd2 > lim * lim) { ++st.culledDistance; continue; } }
        if (s.cullMinAngle > 0.f && b.radius * b.radius < s.cullMinAngle * s.cullMinAngle * cd2) { ++st.culledSize; continue; }
        const float lodLim = s.lodDistance + b.radius;
        const bool beyond = lodLim <= 0.f || cd2 > lodLim * lodLim;
        VisibleChunk v; v.index = bi; v.useLod = beyond && !b.lodVertices.empty(); v.key = std::floor(cd2 * 0.0625f);
        if (v.useLod) ++st.lod;
        out.push_back(v);
    }
    if (s.sortOpaque && out.size() > 1)
        std::sort(out.begin(), out.end(), [](const VisibleChunk& x, const VisibleChunk& y) { return x.key != y.key ? x.key < y.key : x.index < y.index; });
    st.visible = uint32_t(out.size());
}

// Legacy API_isNodeVisible: bounding sphere from the mesh AABB scaled and translated (rotation ignored, as in the legacy draw cull) + 0.2 m.
inline bool proxyVisible(const Frustum& f, const MeshRecord& m, const float pos[3], const float scale[3]) {
    const float cx = (m.aabbMin[0] + m.aabbMax[0]) * 0.5f * scale[0] + pos[0];
    const float cy = (m.aabbMin[1] + m.aabbMax[1]) * 0.5f * scale[1] + pos[1];
    const float cz = (m.aabbMin[2] + m.aabbMax[2]) * 0.5f * scale[2] + pos[2];
    const float ex = (m.aabbMax[0] - m.aabbMin[0]) * scale[0], ey = (m.aabbMax[1] - m.aabbMin[1]) * scale[1], ez = (m.aabbMax[2] - m.aabbMin[2]) * scale[2];
    return sphereInFrustum(f, cx, cy, cz, std::sqrt(ex * ex + ey * ey + ez * ez) * 0.5f + 0.2f);
}

}}  // namespace gfx::scene
