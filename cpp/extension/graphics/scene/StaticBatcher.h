// extension/graphics/scene/StaticBatcher.h — bakes the static proxies of a snapshot into spatial chunks (Stage 7). CPU only.
// Port of render/StaticBatching.cpp: every eligible proxy's triangles are transformed to world space ONCE and grouped by (cell x, cell z,
// texture). A chunk is small enough to be culled, carries a bounding sphere and, when dense, a vertex-clustered LOD copy. The result is plain
// data (StaticBatchSet): GPU upload belongs to the backend (Stage 9). Not ported (documented): instanced vegetation (Foliage_*), shadow-only
// chunks, freeing the source CPU vertices after the bake (the MeshStore keeps them; the engine decides when to drop a mesh).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <vector>
#include "extension/graphics/scene/SceneStore.h"

namespace gfx { namespace scene {

struct BatchConfig {
    float cell = 16.f;                 // chunk edge (m); doubled on each retry
    uint32_t maxAttempts = 4;          // legacy: 4 attempts
    uint32_t maxBatches = 768;         // legacy MAX_BATCHES
    uint32_t maxProxies = 512;         // legacy MAX_NODES_BATCHED: proxies beyond this (in snapshot order) are not baked
    uint32_t maxVertices = 16u << 20;  // hard bound on the baked vertex count (memory safety)
    bool lodEnabled = true;
    float lodCell = 0.35f;             // clustering cell (m)
    uint32_t lodMinVertices = 900;     // only dense chunks get a LOD copy
};

struct StaticBatch {
    TextureHandle texture;
    bool alpha = false;                // alpha-tested material: drawn with the foliage variant, after the opaque chunks
    float cx = 0, cy = 0, cz = 0, radius = 0;   // world-space bounding sphere
    std::vector<SceneVertex> vertices;          // triangle list
    std::vector<SceneVertex> lodVertices;       // empty = no LOD copy
};
struct BakeReport {
    uint32_t proxiesBaked = 0, proxiesSkipped = 0, proxiesOverCap = 0, proxiesBadMesh = 0, chunksDropped = 0, attempts = 0, verticesBaked = 0, lodVertices = 0;
    float cellUsed = 0;
    bool vertexBudgetHit = false;
};
struct StaticBatchSet {
    std::vector<StaticBatch> batches;
    std::vector<ProxyHandle> baked;    // proxies that are inside a chunk (sorted by index/generation: binary searchable)
    uint64_t snapshotVersion = 0;
    bool wasBaked(ProxyHandle h) const { return std::binary_search(baked.begin(), baked.end(), h, lessHandle); }
    static bool lessHandle(const ProxyHandle& a, const ProxyHandle& b) { return a.index() != b.index() ? a.index() < b.index() : a.generation() < b.generation(); }
};

// Vertex clustering (legacy buildLod): snap vertices to a grid (position cell + UV cell), average each cluster, drop collapsed triangles.
inline int buildLod(const SceneVertex* in, int n, float cell, std::vector<SceneVertex>& out) {
    struct Acc { float v[8]; int c; };
    std::unordered_map<unsigned long long, Acc> clusters;
    clusters.reserve(size_t(n));
    std::vector<unsigned long long> keys; keys.resize(size_t(n));
    const float inv = 1.f / cell;
    for (int i = 0; i < n; ++i) {
        const SceneVertex& g = in[i];
        const long long x = (long long)std::floor(g.x * inv), y = (long long)std::floor(g.y * inv), z = (long long)std::floor(g.z * inv);
        const long long uq = (long long)std::floor(g.u * 8.f), vq = (long long)std::floor(g.v * 8.f);
        unsigned long long k = 1469598103934665603ULL;
        const long long parts[5] = {x, y, z, uq, vq};
        for (int p = 0; p < 5; ++p) { k ^= (unsigned long long)parts[p] + 0x9e3779b97f4a7c15ULL + (k << 6) + (k >> 2); k *= 1099511628211ULL; }
        keys[size_t(i)] = k;
        auto ins = clusters.emplace(k, Acc());
        Acc& a = ins.first->second;
        if (ins.second) { std::memset(a.v, 0, sizeof a.v); a.c = 0; }
        a.v[0] += g.x; a.v[1] += g.y; a.v[2] += g.z; a.v[3] += g.nx; a.v[4] += g.ny; a.v[5] += g.nz; a.v[6] += g.u; a.v[7] += g.v; a.c++;
    }
    out.clear(); out.reserve(size_t(n) / 2);
    for (int t = 0; t + 2 < n; t += 3) {
        const unsigned long long k0 = keys[size_t(t)], k1 = keys[size_t(t) + 1], k2 = keys[size_t(t) + 2];
        if (k0 == k1 || k1 == k2 || k0 == k2) continue;
        for (int j = 0; j < 3; ++j) {
            const Acc& a = clusters[keys[size_t(t) + size_t(j)]];
            const float f = 1.f / float(a.c);
            SceneVertex g; g.x = a.v[0] * f; g.y = a.v[1] * f; g.z = a.v[2] * f; g.u = a.v[6] * f; g.v = a.v[7] * f;
            float nx = a.v[3], ny = a.v[4], nz = a.v[5]; const float l = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (l > 1e-6f) { nx /= l; ny /= l; nz /= l; } else { nx = 0; ny = 1; nz = 0; }
            g.nx = nx; g.ny = ny; g.nz = nz;
            out.push_back(g);
        }
    }
    return int(out.size());
}

inline BakeReport bakeStaticBatches(const SceneSnapshot& snap, const MeshStore& meshes, const BatchConfig& cfgIn, StaticBatchSet& out) {
    BakeReport rep;
    out.batches.clear(); out.baked.clear(); out.snapshotVersion = snap.version;
    BatchConfig cfg = cfgIn;
    // Bit-level finiteness first: a comparison-only guard such as !(x >= a) is folded away under -ffast-math, so a non-finite value would pass it.
    if (!allFinite(&cfg.cell, 1) || cfg.cell < 0.01f || cfg.cell >= 1e6f) cfg.cell = 16.f;
    if (!allFinite(&cfg.lodCell, 1) || cfg.lodCell < 0.01f || cfg.lodCell >= 1e6f) cfg.lodCell = 0.35f;
    if (cfg.maxAttempts < 1) cfg.maxAttempts = 1;
    typedef std::tuple<int, int, uint32_t, uint32_t> BKey;      // cell x, cell z, texture index, texture generation (deterministic order)
    std::map<BKey, std::vector<SceneVertex>> buckets;
    std::map<BKey, TextureHandle> keyTex;
    std::set<std::pair<uint32_t, uint32_t>> alphaTex;           // textures used by an alpha-tested / possibly transparent material
    std::vector<ProxyHandle> used;
    float cell = cfg.cell;
    for (uint32_t attempt = 0; attempt < cfg.maxAttempts; ++attempt, cell *= 2.f) {
        buckets.clear(); keyTex.clear(); alphaTex.clear(); used.clear();
        rep = BakeReport(); rep.attempts = attempt + 1; rep.cellUsed = cell;
        uint64_t total = 0;
        uint32_t considered = 0;
        for (const ProxyRecord& pr : snap.proxies) {
            const ProxyDesc& d = pr.desc;
            if (!(d.visible && d.isStatic && !d.noBatch && !d.skin.valid())) { ++rep.proxiesSkipped; continue; }
            if (considered >= cfg.maxProxies) { ++rep.proxiesOverCap; continue; }
            ++considered;
            const MeshRecord* m = meshes.get(d.mesh);
            if (!m) { ++rep.proxiesBadMesh; continue; }
            uint64_t need = 0; for (const MeshPartDesc& p : m->parts) need += uint64_t(p.count / 3) * 3;
            if (total + need > cfg.maxVertices) { rep.vertexBudgetHit = true; ++rep.proxiesOverCap; continue; }
            float M[16]; modelMatrix(d.position, d.yawDeg, d.rotXDeg, d.rotZDeg, d.scale, M);
            const float s0 = d.scale[0], s1 = d.scale[1], s2 = d.scale[2];
            const float i0 = 1.f / (s0 * s0 > 1e-12f ? s0 * s0 : 1.f), i1 = 1.f / (s1 * s1 > 1e-12f ? s1 * s1 : 1.f), i2 = 1.f / (s2 * s2 > 1e-12f ? s2 * s2 : 1.f);
            for (const MeshPartDesc& mp : m->parts) {
                const MaterialDesc* mat = (mp.material >= 0 && size_t(mp.material) < m->materials.size()) ? &m->materials[size_t(mp.material)] : nullptr;
                const TextureHandle tex = mat ? mat->texture : TextureHandle();
                if (tex.valid() && ((mat->alphaCut > 0.f) || !mat->opaqueTexture)) alphaTex.insert({tex.index(), tex.generation()});
                for (int vi = mp.start; vi + 2 < mp.start + mp.count; vi += 3) {
                    SceneVertex t[3];
                    for (int k = 0; k < 3; ++k) {
                        SceneVertex gv = m->vertices[size_t(vi + k)];
                        const float lx = gv.x, ly = gv.y, lz = gv.z;
                        gv.x = M[0] * lx + M[4] * ly + M[8] * lz + M[12];
                        gv.y = M[1] * lx + M[5] * ly + M[9] * lz + M[13];
                        gv.z = M[2] * lx + M[6] * ly + M[10] * lz + M[14];
                        float nx = M[0] * gv.nx * i0 + M[4] * gv.ny * i1 + M[8] * gv.nz * i2;     // (R * S^-1) n, renormalised
                        float ny = M[1] * gv.nx * i0 + M[5] * gv.ny * i1 + M[9] * gv.nz * i2;
                        float nz = M[2] * gv.nx * i0 + M[6] * gv.ny * i1 + M[10] * gv.nz * i2;
                        const float nl = std::sqrt(nx * nx + ny * ny + nz * nz); if (nl > 1e-8f) { nx /= nl; ny /= nl; nz /= nl; }
                        gv.nx = nx; gv.ny = ny; gv.nz = nz; t[k] = gv;
                    }
                    const float mx = (t[0].x + t[1].x + t[2].x) * (1.f / 3.f), mz = (t[0].z + t[1].z + t[2].z) * (1.f / 3.f);
                    const BKey key((int)std::floor(mx / cell), (int)std::floor(mz / cell), tex.index(), tex.generation());
                    keyTex.emplace(key, tex);
                    std::vector<SceneVertex>& b = buckets[key];
                    b.insert(b.end(), t, t + 3);
                }
            }
            total += need; used.push_back(pr.handle); ++rep.proxiesBaked;
        }
        if (buckets.size() <= cfg.maxBatches) break;
    }
    uint32_t verts = 0, lodVerts = 0;
    for (auto& kv : buckets) {
        if (out.batches.size() >= cfg.maxBatches) { ++rep.chunksDropped; continue; }
        std::vector<SceneVertex>& v = kv.second;
        const int n = int(v.size()); if (!n) continue;
        float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
        for (const SceneVertex& g : v) {
            mn[0] = std::fmin(mn[0], g.x); mn[1] = std::fmin(mn[1], g.y); mn[2] = std::fmin(mn[2], g.z);
            mx[0] = std::fmax(mx[0], g.x); mx[1] = std::fmax(mx[1], g.y); mx[2] = std::fmax(mx[2], g.z);
        }
        StaticBatch b;
        b.texture = keyTex[kv.first];
        b.alpha = b.texture.valid() && alphaTex.count({b.texture.index(), b.texture.generation()}) != 0;
        b.cx = (mn[0] + mx[0]) * .5f; b.cy = (mn[1] + mx[1]) * .5f; b.cz = (mn[2] + mx[2]) * .5f;
        const float ex = mx[0] - mn[0], ey = mx[1] - mn[1], ez = mx[2] - mn[2];
        b.radius = 0.5f * std::sqrt(ex * ex + ey * ey + ez * ez) + 0.1f;
        if (cfg.lodEnabled && uint32_t(n) >= cfg.lodMinVertices) {
            std::vector<SceneVertex> lod;
            const int ln = buildLod(v.data(), n, cfg.lodCell, lod);
            if (ln > 0 && ln < n * 3 / 4) { lodVerts += uint32_t(ln); b.lodVertices = std::move(lod); }
        }
        verts += uint32_t(n);
        b.vertices = std::move(v);
        out.batches.push_back(std::move(b));
    }
    rep.verticesBaked = verts; rep.lodVertices = lodVerts;
    out.baked = used; std::sort(out.baked.begin(), out.baked.end(), StaticBatchSet::lessHandle);
    return rep;
}

}}  // namespace gfx::scene
