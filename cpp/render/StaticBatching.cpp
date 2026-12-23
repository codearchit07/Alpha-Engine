// =============================================================================
// render/StaticBatching.cpp  -  Baking static meshes into spatial batches
// (shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
// Every visible, non-noBatch, non-character node's triangles are transformed to world space ONCE and grouped by
// (texture, spatial cell). A batch is therefore small enough to be culled: outside the frustum it is not drawn, beyond
// render.drawDistance it is not drawn, beyond render.lodDistance its vertex-clustered LOD copy is drawn. The same batches
// feed the shadow pass (only chunks that touch the shadow area are drawn), replacing the per-node shadow draws.
#include "render/RenderInternal.h"
#include "render/VertexArrays.h"
#include <map>
#include <set>
#include <tuple>
#include <vector>
#include <unordered_map>

namespace {

typedef std::tuple<int,int,GLuint> BKey;   // cell x, cell z, texture

// Vertex clustering: snap vertices to a grid (position cell + UV cell, so texture seams are not merged), average each
// cluster, drop triangles that collapse. A cheap, deterministic LOD for static triangle soup.
int buildLod(const GPUVert* in, int n, float cell, std::vector<GPUVert>& out) {
    struct Acc { float v[8]; int c; };
    std::unordered_map<unsigned long long, Acc> clusters;
    clusters.reserve((size_t)n);
    std::vector<unsigned long long> keys((size_t)n);
    const float inv = 1.f / cell;
    for (int i = 0; i < n; i++) {
        const GPUVert& g = in[i];
        long long x = (long long)floorf(g.x * inv), y = (long long)floorf(g.y * inv), z = (long long)floorf(g.z * inv);
        long long uq = (long long)floorf(g.u * 8.f), vq = (long long)floorf(g.v * 8.f);
        unsigned long long k = 1469598103934665603ULL;
        long long parts[5] = {x, y, z, uq, vq};
        for (int p = 0; p < 5; p++) { k ^= (unsigned long long)parts[p] + 0x9e3779b97f4a7c15ULL + (k << 6) + (k >> 2); k *= 1099511628211ULL; }
        keys[(size_t)i] = k;
        Acc& a = clusters[k];
        if (a.c == 0) memset(a.v, 0, sizeof(a.v));
        a.v[0]+=g.x; a.v[1]+=g.y; a.v[2]+=g.z; a.v[3]+=g.nx; a.v[4]+=g.ny; a.v[5]+=g.nz; a.v[6]+=g.u; a.v[7]+=g.v; a.c++;
    }
    out.clear(); out.reserve((size_t)n / 2);
    for (int t = 0; t + 2 < n; t += 3) {
        unsigned long long k0 = keys[(size_t)t], k1 = keys[(size_t)t+1], k2 = keys[(size_t)t+2];
        if (k0 == k1 || k1 == k2 || k0 == k2) continue;
        for (int j = 0; j < 3; j++) {
            const Acc& a = clusters[keys[(size_t)t + j]];
            float f = 1.f / (float)a.c;
            GPUVert g; g.x=a.v[0]*f; g.y=a.v[1]*f; g.z=a.v[2]*f; g.u=a.v[6]*f; g.v=a.v[7]*f;
            float nx=a.v[3], ny=a.v[4], nz=a.v[5], l = sqrtf(nx*nx+ny*ny+nz*nz);
            if (l > 1e-6f) { nx/=l; ny/=l; nz/=l; } else { nx=0; ny=1; nz=0; }
            g.nx=nx; g.ny=ny; g.nz=nz;
            out.push_back(g);
        }
    }
    return (int)out.size();
}

GLuint upload(const GPUVert* v, int n) {
    GLuint vbo; glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, n * (int)sizeof(GPUVert), v, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return vbo;
}

bool batchable(Node3D* e) {
    return e && !e->noBatch && !as<Character3D>(e) && e->parentId < 0 && !e->attachNode[0] && isVisible(e);
}

} // namespace

int Batch_buildLod(const GPUVert* in, int n, float cell, std::vector<GPUVert>& out) { return buildLod(in, n, cell, out); }

void API_bakeBatch(Node3D* const* nodes, int nodeCount) {
    API_clearBatch();
    if (!nodes || nodeCount <= 0) return;

    std::map<BKey, std::vector<GPUVert>> buckets;
    std::set<GLuint> alphaTex;             // textures used by an alpha-tested / possibly transparent material: their chunks need the alpha test
    float cell = 16.f;
    std::vector<int> used;
    for (int attempt = 0; attempt < 4; attempt++, cell *= 2.f) {   // too many chunks -> bigger cells
        buckets.clear(); used.clear();
        Foliage_reset();                       // vegetation instances are registered again on every attempt
        alphaTex.clear();
        for (int ni = 0; ni < nodeCount && ni < MAX_NODES_BATCHED; ni++) {
            Node3D* e = nodes[ni];
            if (!batchable(e)) continue;
            int mi = meshIndexOf(e); if (mi < 0 || mi >= gMeshCount) continue;
            Mesh* m = &gMeshes[mi]; if (!m->cpuVerts) continue;
            // full model matrix (position, Euler rotation X/Y/Z, scale): rotation x / z in the scene file now works
            float M[16]; nodeModelMatrix(e, e->transform.position, e->transform.rotation.y, M);
            if (Foliage_tryAdd(e, mi, M)) { used.push_back(ni); continue; }   // vegetation: drawn instanced (render/Foliage.cpp), not baked
            const float s0 = e->transform.scale.x, s1 = e->transform.scale.y, s2 = e->transform.scale.z;
            const float i0 = 1.f / (s0*s0 > 1e-12f ? s0*s0 : 1.f), i1 = 1.f / (s1*s1 > 1e-12f ? s1*s1 : 1.f), i2 = 1.f / (s2*s2 > 1e-12f ? s2*s2 : 1.f);
            for (int pi = 0; pi < m->partCount; pi++) {
                const MeshPart& mp = m->parts[pi];
                const GLuint tex = (mp.mat >= 0 && mp.mat < m->matCount) ? m->mats[mp.mat].tex : 0;
                // opaque = no alpha cut AND a texture known to have no alpha channel (an ETC2 upload) or none at all; anything else keeps the alpha test
                if (tex && ((mp.mat >= 0 && mp.mat < m->matCount && m->mats[mp.mat].alphaCut > 0.f) || !API_isTextureOpaque(tex))) alphaTex.insert(tex);
                for (int vi = mp.start; vi + 2 < mp.start + mp.count; vi += 3) {
                    GPUVert t[3];
                    for (int k = 0; k < 3; k++) {
                        GPUVert gv = m->cpuVerts[vi + k];
                        const float lx = gv.x, ly = gv.y, lz = gv.z;
                        gv.x = M[0]*lx + M[4]*ly + M[8]*lz  + M[12];
                        gv.y = M[1]*lx + M[5]*ly + M[9]*lz  + M[13];
                        gv.z = M[2]*lx + M[6]*ly + M[10]*lz + M[14];
                        // normal: (R * S^-1) n = sum(column_i * n_i / s_i^2), renormalised
                        float nx = M[0]*gv.nx*i0 + M[4]*gv.ny*i1 + M[8]*gv.nz*i2;
                        float ny = M[1]*gv.nx*i0 + M[5]*gv.ny*i1 + M[9]*gv.nz*i2;
                        float nz = M[2]*gv.nx*i0 + M[6]*gv.ny*i1 + M[10]*gv.nz*i2;
                        float nl = sqrtf(nx*nx + ny*ny + nz*nz); if (nl > 1e-8f) { nx/=nl; ny/=nl; nz/=nl; }
                        gv.nx = nx; gv.ny = ny; gv.nz = nz;
                        t[k] = gv;
                    }
                    const float mx = (t[0].x + t[1].x + t[2].x) * (1.f/3.f), mz = (t[0].z + t[1].z + t[2].z) * (1.f/3.f);
                    std::vector<GPUVert>& b = buckets[BKey((int)floorf(mx / cell), (int)floorf(mz / cell), tex)];
                    b.insert(b.end(), t, t + 3);
                }
            }
            used.push_back(ni);
        }
        if ((int)buckets.size() <= MAX_BATCHES) break;
        LOGW("[Batch] %d chunks (> %d) with %.0f m cells: retrying with bigger cells", (int)buckets.size(), MAX_BATCHES, cell);
    }

    const bool lodOn = gSettings.render.lodEnabled && gSettings.render.lodCell > 0.01f;
    int totalVerts = 0, totalLod = 0;
    for (auto& kv : buckets) {
        if (gBatchCount >= MAX_BATCHES) { LOGE("[Batch] MAX_BATCHES reached: %d chunks dropped", (int)buckets.size()); break; }
        std::vector<GPUVert>& v = kv.second;
        const int n = (int)v.size(); if (!n) continue;
        float mn[3] = { 1e30f, 1e30f, 1e30f }, mxv[3] = { -1e30f, -1e30f, -1e30f };
        for (const GPUVert& g : v) {
            mn[0]=fminf(mn[0],g.x); mn[1]=fminf(mn[1],g.y); mn[2]=fminf(mn[2],g.z);
            mxv[0]=fmaxf(mxv[0],g.x); mxv[1]=fmaxf(mxv[1],g.y); mxv[2]=fmaxf(mxv[2],g.z);
        }
        StaticBatch b = {};
        b.tex = std::get<2>(kv.first); b.vertCount = n; b.vbo = upload(v.data(), n);
        b.alpha = b.tex != 0 && alphaTex.count(b.tex) != 0;
        b.cx = (mn[0]+mxv[0])*.5f; b.cy = (mn[1]+mxv[1])*.5f; b.cz = (mn[2]+mxv[2])*.5f;
        const float ex = mxv[0]-mn[0], ey = mxv[1]-mn[1], ez = mxv[2]-mn[2];
        b.radius = 0.5f*sqrtf(ex*ex+ey*ey+ez*ez) + 0.1f;
        if (lodOn && n >= 900) {          // only worth it for dense chunks
            std::vector<GPUVert> lod;
            const int ln = buildLod(v.data(), n, gSettings.render.lodCell, lod);
            if (ln > 0 && ln < n * 3 / 4) { b.lodVbo = upload(lod.data(), ln); b.lodVerts = ln; totalLod += ln; }
        }
        totalVerts += n;
        gBatches[gBatchCount++] = b;
    }
    Foliage_finish();
    for (int ni : used) gNodeBatched[ni] = true;
    LOGI("[Batch] %d nodes -> %d chunks, %d verts (%d in LOD copies), cell=%.0fm", (int)used.size(), gBatchCount, totalVerts, totalLod, cell);

    // Free CPU copies — not needed after bake
    for (int i = 0; i < gMeshCount; i++)
        if (gMeshes[i].cpuVerts) { MM_FREE(gMeshes[i].cpuVerts); gMeshes[i].cpuVerts = nullptr; }
}

void API_clearBatch() {
    Foliage_clear();
    for (int i = 0; i < gBatchCount; i++) {
        VAO::DestroyBatch(gBatches[i]);                          // the vertex array objects first, then the buffers they point at
        if (gBatches[i].vbo)    glDeleteBuffers(1, &gBatches[i].vbo);
        if (gBatches[i].lodVbo) glDeleteBuffers(1, &gBatches[i].lodVbo);
    }
    gBatchCount = 0; memset(gBatches, 0, sizeof(gBatches)); memset(gNodeBatched, 0, sizeof(gNodeBatched));
}
