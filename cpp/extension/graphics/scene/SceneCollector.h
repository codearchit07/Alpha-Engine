// extension/graphics/scene/SceneCollector.h — per-frame visibility collection (Stage 7). Reads an immutable snapshot and a baked chunk set,
// writes a PreparedScene made of plain values (handles, matrices, indices): it holds no pointer into the stores, the snapshot or the batch
// set, so later scene mutation, mesh destruction or a re-bake cannot change or invalidate it. A PreparedScene is call/frame scoped and is
// the input Stage 8 (render graph / pass planners) will turn into FramePlan passes; Stage 7 does NOT touch FramePlan or the backend.
#pragma once
#include <cstdint>
#include <vector>
#include "extension/graphics/scene/SceneCull.h"
#include "extension/graphics/scene/SkinPrep.h"

namespace gfx { namespace scene {

struct CameraDesc { float viewProj[16] = {}; float position[3] = {0, 0, 0}; };
struct CollectorConfig { CullSettings cull; uint32_t maxBones = 72; uint32_t maxDynamicItems = 8192; };

struct DynamicItem {
    ProxyHandle proxy; MeshHandle mesh;
    float model[16] = {};
    bool castsShadow = true;
    int32_t paletteOffset = -1;     // vec4 index into PreparedScene::palette, -1 = not skinned / no pose
    uint32_t paletteVecs = 0;
};
struct CollectStats {
    uint32_t proxies = 0, hidden = 0, baked = 0, staleMesh = 0, culledDynamic = 0, dynamicVisible = 0, skinned = 0, skinnedNoPose = 0, overCap = 0;
    bool rejectedCamera = false, rejectedConfig = false;
};
struct PreparedScene {
    uint64_t snapshotVersion = 0;
    std::vector<VisibleChunk> chunks;       // static chunks to draw (indices into the StaticBatchSet used for the call)
    std::vector<DynamicItem> dynamics;      // non-baked visible proxies in snapshot order
    std::vector<float> palette;             // packed bone palettes (vec4 units: 4 floats)
    CullStats cull; CollectStats stats;
};

inline bool collectScene(const SceneSnapshot& snap, const StaticBatchSet& batches, const MeshStore& meshes, const CameraDesc& cam, const CollectorConfig& cfg, PreparedScene& out) {
    out.chunks.clear(); out.dynamics.clear(); out.palette.clear(); out.cull = CullStats(); out.stats = CollectStats();
    out.snapshotVersion = snap.version;
    if (!allFinite(cam.viewProj, 16) || !allFinite(cam.position, 3)) { out.stats.rejectedCamera = true; return false; }
    if (!allFinite(&cfg.cull.drawDistance, 1) || !allFinite(&cfg.cull.lodDistance, 1) || !allFinite(&cfg.cull.cullMinAngle, 1)) { out.stats.rejectedConfig = true; return false; }
    const Frustum fr = extractFrustum(cam.viewProj);
    cullChunks(batches, &fr, cam.position, cfg.cull, out.chunks, out.cull);
    for (const ProxyRecord& pr : snap.proxies) {
        ++out.stats.proxies;
        const ProxyDesc& d = pr.desc;
        if (!d.visible) { ++out.stats.hidden; continue; }
        if (batches.snapshotVersion == snap.version && batches.wasBaked(pr.handle)) { ++out.stats.baked; continue; }
        const MeshRecord* m = meshes.get(d.mesh);
        if (!m) { ++out.stats.staleMesh; continue; }
        if (!proxyVisible(fr, *m, d.position, d.scale)) { ++out.stats.culledDynamic; continue; }
        if (out.dynamics.size() >= cfg.maxDynamicItems) { ++out.stats.overCap; continue; }
        DynamicItem it; it.proxy = pr.handle; it.mesh = d.mesh; it.castsShadow = d.castsShadow;
        modelMatrix(d.position, d.yawDeg, d.rotXDeg, d.rotZDeg, d.scale, it.model);
        if (d.skin.valid()) {
            ++out.stats.skinned;
            const uint32_t bones = uint32_t(pr.pose.size() / 16);
            if (bones == 0) ++out.stats.skinnedNoPose;
            else { it.paletteOffset = int32_t(out.palette.size() / 4); it.paletteVecs = packBonePalette(pr.pose.data(), bones, cfg.maxBones, out.palette); }
        }
        out.dynamics.push_back(it); ++out.stats.dynamicVisible;
    }
    return true;
}

}}  // namespace gfx::scene
