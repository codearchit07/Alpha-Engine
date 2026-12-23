// =============================================================================
// world/WorldCollision.cpp  -  World-triangle cache, capsule-vs-world collision resolve, segment-vs-shape tests
// (split out of the old world/*.cpp; shared state: WorldInternal.h, public API: World.h)
// =============================================================================
#include "world/WorldInternal.h"
#include <algorithm>
#include <vector>

namespace WorldInternal {

// =============================================================================
// FIX: Static world-tri cache
// =============================================================================
// BEFORE: buildWorldTris() was called inside resolveCollisions() which runs
//         every FixedUpdate (50 Hz) for every moving entity.  With two houses
//         and a tree (~20 k triangles total) this was copying ~20 k ColTri
//         structs 100+ times per second → primary FPS drop culprit.
//
// AFTER:  The world-tri array is built ONCE on loadScene() and reused.
//         gWorldTrisDirty is set whenever static geometry changes.
//         Cost per resolveCollisions() call: zero allocation, zero memcpy.
// =============================================================================
// ── World tri cache — flat array of world-space triangles ────────────────────
// Max 8 192 triangles total (was STAGE_FACES/4 = 32 768).
// 8 192 × 36 bytes = 294 KB — fits comfortably in low-RAM devices.
// A tree has ~2 000–4 000 tris; a house ~4 000–8 000.
TDWorld::ColTri gCachedWorldTris[MAX_WORLD_TRIS];
static int             gCachedWorldTriCount = 0;
static bool            gWorldTrisDirty      = true;
static unsigned        gWorldTriGeneration  = 0;      // +1 each time the cache is rebuilt (the debug view re-uploads only then)

// ── Per-node AABB broad-phase table ──────────────────────────────────────────
// For each MeshCollider3D node we store the world-space AABB of its triangles plus
// the [triStart, triEnd) range in gCachedWorldTris.  ResolveCapsuleVsMesh
// tests the AABB first (6 compares) and skips the whole node if the capsule
// is farther away than radius+SKIN_WIDTH — eliminating >95% of triangle tests
// at normal play distances.
ColNodeAABB gColNodeAABBs[MAX_COLNODES];
int         gColNodeCount = 0;

int gTriChunk[MAX_WORLD_TRIS];
static void rebuildWorldTriCache();

// ── Spatial grid over the world triangles (cells on the XZ plane) ────────────────────────────────────────────────────────────────
// Every triangle is listed in each cell its bounding box touches; a triangle touching more than kBigCells cells (a ground plane, a long
// wall) goes in a short 'big' list that every query scans instead, so the grid stays small. A query reads the cells under its box.
namespace {
constexpr int kBigCells = 64;
std::vector<int> sCellStart, sCellItems, sBig;
float    sGX0 = 0.f, sGZ0 = 0.f, sCell = 4.f;
int      sNX = 0, sNZ = 0;
uint32_t sStamp[MAX_WORLD_TRIS];
uint32_t sStampCtr = 0;

inline void triBox(const TDWorld::ColTri& t, float* mn, float* mx) {
    mn[0] = fminf(t.a.x, fminf(t.b.x, t.c.x)); mx[0] = fmaxf(t.a.x, fmaxf(t.b.x, t.c.x));
    mn[1] = fminf(t.a.y, fminf(t.b.y, t.c.y)); mx[1] = fmaxf(t.a.y, fmaxf(t.b.y, t.c.y));
    mn[2] = fminf(t.a.z, fminf(t.b.z, t.c.z)); mx[2] = fmaxf(t.a.z, fmaxf(t.b.z, t.c.z));
}

void buildTriGrid() {
    sCellStart.clear(); sCellItems.clear(); sBig.clear(); sNX = sNZ = 0;
    const int n = gCachedWorldTriCount;
    if (n <= 0) return;
    float gx0 = 1e30f, gz0 = 1e30f, gx1 = -1e30f, gz1 = -1e30f;
    for (int i = 0; i < n; i++) {
        float mn[3], mx[3]; triBox(gCachedWorldTris[i], mn, mx);
        gx0 = fminf(gx0, mn[0]); gx1 = fmaxf(gx1, mx[0]); gz0 = fminf(gz0, mn[2]); gz1 = fmaxf(gz1, mx[2]);
    }
    sGX0 = gx0; sGZ0 = gz0;
    sCell = fmaxf(4.f, fmaxf(gx1 - gx0, gz1 - gz0) / 128.f);               // at most ~128 cells per axis
    sNX = (int)((gx1 - gx0) / sCell) + 1; sNZ = (int)((gz1 - gz0) / sCell) + 1;
    std::vector<int> cnt((size_t)sNX * sNZ + 1, 0);
    std::vector<char> big((size_t)n, 0);
    auto range = [&](const float* mn, const float* mx, int& x0, int& x1, int& z0, int& z1) {
        x0 = (int)((mn[0] - sGX0) / sCell); x1 = (int)((mx[0] - sGX0) / sCell);
        z0 = (int)((mn[2] - sGZ0) / sCell); z1 = (int)((mx[2] - sGZ0) / sCell);
        x0 = std::max(x0, 0); z0 = std::max(z0, 0); x1 = std::min(x1, sNX - 1); z1 = std::min(z1, sNZ - 1);
    };
    for (int i = 0; i < n; i++) {
        float mn[3], mx[3]; triBox(gCachedWorldTris[i], mn, mx);
        int x0, x1, z0, z1; range(mn, mx, x0, x1, z0, z1);
        if ((x1 - x0 + 1) * (z1 - z0 + 1) > kBigCells) { big[i] = 1; sBig.push_back(i); continue; }
        for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) cnt[(size_t)z * sNX + x + 1]++;
    }
    sCellStart.assign((size_t)sNX * sNZ + 1, 0);
    for (size_t c = 0; c < (size_t)sNX * sNZ; c++) sCellStart[c + 1] = sCellStart[c] + cnt[c + 1];
    sCellItems.assign((size_t)sCellStart.back(), 0);
    std::vector<int> fill(sCellStart.begin(), sCellStart.end() - 1);
    for (int i = 0; i < n; i++) {
        if (big[i]) continue;
        float mn[3], mx[3]; triBox(gCachedWorldTris[i], mn, mx);
        int x0, x1, z0, z1; range(mn, mx, x0, x1, z0, z1);
        for (int z = z0; z <= z1; z++) for (int x = x0; x <= x1; x++) sCellItems[(size_t)fill[(size_t)z * sNX + x]++] = i;
    }
    LOGI("[WorldTri] grid %dx%d cells of %.1fm, %d cell entries, %d big triangles", sNX, sNZ, sCell, (int)sCellItems.size(), (int)sBig.size());
}
}  // namespace

int worldTrisInBox(float minX, float minY, float minZ, float maxX, float maxY, float maxZ, int* out, int maxOut) {
    if (gWorldTrisDirty) rebuildWorldTriCache();
    if (gCachedWorldTriCount <= 0 || maxOut <= 0) return 0;
    if (++sStampCtr == 0) { memset(sStamp, 0, sizeof(sStamp)); sStampCtr = 1; }
    int cnt = 0;
    auto consider = [&](int ti) {
        if (sStamp[ti] == sStampCtr) return;                  // already listed (a triangle sits in several cells)
        sStamp[ti] = sStampCtr;
        float mn[3], mx[3]; triBox(gCachedWorldTris[ti], mn, mx);
        if (mx[0] < minX || mn[0] > maxX || mx[1] < minY || mn[1] > maxY || mx[2] < minZ || mn[2] > maxZ) return;   // not really near
        if (cnt < maxOut) out[cnt++] = ti;
    };
    for (int ti : sBig) consider(ti);
    int x0 = (int)floorf((minX - sGX0) / sCell), x1 = (int)floorf((maxX - sGX0) / sCell);
    int z0 = (int)floorf((minZ - sGZ0) / sCell), z1 = (int)floorf((maxZ - sGZ0) / sCell);
    if (x1 < 0 || z1 < 0 || x0 >= sNX || z0 >= sNZ) return cnt;
    x0 = std::max(x0, 0); z0 = std::max(z0, 0); x1 = std::min(x1, sNX - 1); z1 = std::min(z1, sNZ - 1);
    for (int z = z0; z <= z1; z++)
        for (int x = x0; x <= x1; x++) {
            const size_t c = (size_t)z * sNX + x;
            for (int k = sCellStart[c]; k < sCellStart[c + 1]; k++) consider(sCellItems[k]);
        }
    return cnt;
}

static void rebuildWorldTriCache()
{
    gCachedWorldTriCount = 0;
    gColNodeCount        = 0;

    // local point -> world with the node's full model matrix (position, Euler rotation X/Y/Z, scale)
    auto transformPt = [](const Vector3& p, const float* M) -> Vector3 {
        return { M[0]*p.x + M[4]*p.y + M[8]*p.z  + M[12],
                 M[1]*p.x + M[5]*p.y + M[9]*p.z  + M[13],
                 M[2]*p.x + M[6]*p.y + M[10]*p.z + M[14] };
    };

    for (int i = 0; i < gNodeCount; i++) {
        const Node3D* e = gNodes[i];
        // Only MeshCollider3D nodes (collider.shape == Mesh) contribute triangles; characters collide as capsules.
        if (!isMeshCollider(e) || e->inactive || as<Character3D>(e)) continue;
        {   const Collision3D* mc = as<Collision3D>(e); if (!mc->collider.enabled || mc->collider.isTrigger) continue; }
        if (meshIndexOf(e) < 0 || meshIndexOf(e) >= gMeshCount) continue;
        const Mesh* m = &gMeshes[meshIndexOf(e)];
        if (!m->ctris || m->triCount <= 0) continue;
        if (gColNodeCount >= MAX_COLNODES) break;

        float tx = e->transform.position.x, ty = e->transform.position.y, tz = e->transform.position.z;
        float ry = e->transform.rotation.y;
        float sx = e->transform.scale.x, sy = e->transform.scale.y, sz = e->transform.scale.z;

        // World-space triangles of this node, bucketed into ~3 m cells so ONE big model (the house) becomes many small
        // chunks. A character query then only touches the chunks around it instead of every triangle of the house, and
        // the old 8192-triangle cap no longer cuts the model off.
        float nodeM[16]; nodeModelMatrix(e, Vector3(tx, ty, tz), ry, nodeM);
        (void)sx; (void)sy; (void)sz;
        struct WT { ColTri t; long long key; };
        static std::vector<WT> wt; wt.clear();
        const float CELL = 3.f;
        for (int t = 0; t < m->triCount; t++) {
            const ColTri& src = m->ctris[t];
            WT w;
            w.t.a = transformPt(src.a, nodeM);
            w.t.b = transformPt(src.b, nodeM);
            w.t.c = transformPt(src.c, nodeM);
            const float cx = (w.t.a.x + w.t.b.x + w.t.c.x) * (1.f/3.f), cz = (w.t.a.z + w.t.b.z + w.t.c.z) * (1.f/3.f);
            w.key = ((long long)(int)floorf(cx / CELL) << 32) ^ (long long)(unsigned int)(int)floorf(cz / CELL);
            wt.push_back(w);
        }
        std::sort(wt.begin(), wt.end(), [](const WT& l, const WT& r) { return l.key < r.key; });
        if (gCachedWorldTriCount + (int)wt.size() > MAX_WORLD_TRIS)
            LOGE("[WorldTri] '%s': %d triangles do not fit (MAX_WORLD_TRIS=%d): the rest has NO collision", e->name, (int)wt.size(), MAX_WORLD_TRIS);

        size_t i0 = 0;
        while (i0 < wt.size() && gCachedWorldTriCount < MAX_WORLD_TRIS) {
            size_t i1 = i0; while (i1 < wt.size() && wt[i1].key == wt[i0].key) i1++;
            if (gColNodeCount >= MAX_COLNODES) { LOGE("[WorldTri] MAX_COLNODES reached: part of the level has no collision"); break; }
            float mnX= 1e30f,mnY= 1e30f,mnZ= 1e30f, mxX=-1e30f,mxY=-1e30f,mxZ=-1e30f;
            const int triStart = gCachedWorldTriCount;
            for (size_t k = i0; k < i1 && gCachedWorldTriCount < MAX_WORLD_TRIS; k++) {
                const ColTri& tr = wt[k].t;
                gCachedWorldTris[gCachedWorldTriCount++] = tr;
                const Vector3* v[3] = { &tr.a, &tr.b, &tr.c };
                for (int q = 0; q < 3; q++) {
                    if (v[q]->x<mnX) mnX=v[q]->x; if (v[q]->x>mxX) mxX=v[q]->x;
                    if (v[q]->y<mnY) mnY=v[q]->y; if (v[q]->y>mxY) mxY=v[q]->y;
                    if (v[q]->z<mnZ) mnZ=v[q]->z; if (v[q]->z>mxZ) mxZ=v[q]->z;
                }
            }
            for (int t = triStart; t < gCachedWorldTriCount; t++) gTriChunk[t] = gColNodeCount;
            gColNodeAABBs[gColNodeCount++] = { mnX, mnY, mnZ, mxX, mxY, mxZ, triStart, gCachedWorldTriCount, e };
            i0 = i1;
        }
    }
    gWorldTrisDirty = false;
    gWorldTriGeneration++;
    buildTriGrid();
    LOGI("[WorldTri] Rebuilt: %d tris, %d nodes", gCachedWorldTriCount, gColNodeCount);
}

// Call after loadScene() or whenever static geometry changes.
void InvalidateWorldTriCache() { gWorldTrisDirty = true; }
unsigned debugWorldTrisGeneration() { if (gWorldTrisDirty) rebuildWorldTriCache(); return gWorldTriGeneration; }
const TDWorld::ColTri* debugWorldTris(int& count) { if (gWorldTrisDirty) rebuildWorldTriCache(); count = gCachedWorldTriCount; return gCachedWorldTris; }

// Single-pass collision + depenetration for a node.
// outNormal receives deepest contact normal.
// Returns true if resolved.
bool resolveCollisions(Node3D* node, Vector3* outNormal)
{
    if (!node||charRadius(node)<=0.f||charHeight(node)<=0.f) {
        if (outNormal) *outNormal=Vector3::Zero();
        return false;
    }

    // ── Phase 1: Mesh-triangle test (for nodes without a registered collider) ──
    if (gWorldTrisDirty) rebuildWorldTriCache();

    Vector3 pos(node->transform.position.x, node->transform.position.y, node->transform.position.z);
    Vector3 hitN = Vector3::Zero();
    bool any = false;

    // ── Phase 1: Mesh collision with AABB broad-phase ─────────────────────────
    // For each mesh-collider node we first test its world-space AABB against the
    // capsule's swept volume (pos ± radius+SKIN in all axes).  Only nodes whose
    // AABB overlaps are tested triangle-by-triangle.  On a typical scene this
    // reduces triangle tests from ~20 000/step down to ~300–600/step.
    if (gColNodeCount > 0) {
        const float R = charRadius(node) + SKIN_WIDTH;
        const float capMinY = pos.y;
        const float capMaxY = pos.y + charHeight(node);

        // Only the triangles NEAR the capsule (spatial grid): a house with thousands of triangles costs what its few nearby faces cost
        static int idx[MAX_NEAR_TRIS];
        static TDWorld::ColTri nearTris[MAX_NEAR_TRIS];
        const int nn = worldTrisInBox(pos.x - R, capMinY, pos.z - R, pos.x + R, capMaxY, pos.z + R, idx, MAX_NEAR_TRIS);
        for (int k = 0; k < nn; k++) nearTris[k] = gCachedWorldTris[idx[k]];
        if (nn > 0 && GetCollisionWorld().ResolveCapsuleVsMesh(pos, charRadius(node), charHeight(node), nearTris, nn, &hitN)) any = true;
        node->transform.position.x=pos.x; node->transform.position.y=pos.y; node->transform.position.z=pos.z;
    }

    // ── Phase 2: registered Box / Sphere / Capsule colliders, each as its own shape (CharacterMovement.cpp) ──
    {
        Vector3 p2(node->transform.position.x, node->transform.position.y, node->transform.position.z);
        Vector3 n2 = Vector3::Zero();
        if (resolveRegisteredColliders(p2, charRadius(node), charHeight(node), &n2)) {
            node->transform.position.x = p2.x; node->transform.position.y = p2.y; node->transform.position.z = p2.z;
            if (!any) hitN = n2;
            any = true;
        }
    }

    if (outNormal) *outNormal = hitN;
    return any;
}

// =============================================================================
// Segment vs sphere
// =============================================================================
bool segVsSphere(Vector3 A,Vector3 B,Vector3 C,float sr,float* hitT)
{
    Vector3 d=B-A, oc=A-C;
    float a=Vector3::Dot(d,d); if (a<1e-10f) return false;
    float b=2.f*Vector3::Dot(oc,d);
    float c=Vector3::Dot(oc,oc)-sr*sr;
    float disc=b*b-4.f*a*c; if (disc<0.f) return false;
    float sq=sqrtf(disc);
    float t0=(-b-sq)/(2.f*a), t1=(-b+sq)/(2.f*a);
    float t=-1.f;
    if (t0>=0.f&&t0<=1.f) t=t0; else if (t1>=0.f&&t1<=1.f) t=t1;
    if (t<0.f) return false;
    if (hitT)*hitT=t; return true;
}

// =============================================================================
// Segment vs capsule (for bullet / enemy hit testing)
// =============================================================================
bool segVsCapsule(Vector3 rA,Vector3 rB,Vector3 cA,Vector3 cB,float cr,float* hitT)
{
    float s,t;
    float d2=SegmentSegmentDistSq(rA,rB,cA,cB,s,t);
    if (d2>cr*cr) return false;
    if (hitT)*hitT=s; return true;
}
}  // namespace WorldInternal

