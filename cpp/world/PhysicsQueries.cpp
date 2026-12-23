// =============================================================================
// world/PhysicsQueries.cpp  -  Physics.Raycast / RaycastAll / SphereCast / BoxCast / CheckSphere / CheckBox /
//                              OverlapSphere / OverlapBox, and the segment test bullets use
// =============================================================================
// What a query sees:
//   * every enabled collider: the registered ones (static scene objects) AND the colliders of Collision3D nodes
//     (characters, simulated bodies, ...). Each collider is refreshed from its node first, so a node a script just
//     moved is tested where it is NOW.
//   * solid nodes that have a mesh but no collider shape (their triangles).
// Rays ignore trigger colliders unless asked (includeTriggers); Check* ignore them too; Overlap* report them (so a script can find trigger volumes).
// SphereCast / BoxCast sweep the shape as the collider grown by the cast's size (exact for spheres and capsules, a
// slightly generous box for boxes: corners are not rounded).
// `layerMask` bit i = layer i is considered; `ignore` (usually the caller's own node) is skipped together with everything below it.
// =============================================================================
#include "world/WorldInternal.h"
#include "world/Layers.h"
#include <algorithm>

namespace TDWorld {

namespace {

struct Cand { Collider* c; Node3D* node; };

// n is root or lies below it (depth-limited walk up the parents)
static bool isPartOf(Node3D* n, const Node3D* root) {
    for (int depth = 0; n && depth < 16; depth++) {
        if (n == root) return true;
        n = n->parentId >= 0 ? findNodeById(n->parentId) : nullptr;
    }
    return false;
}

constexpr int MAX_CAND = 160;

bool isRegistered(const Collider* c) {
    const CollisionWorld& cw = GetCollisionWorld();
    for (int i = 0; i < cw.count; i++) if (cw.colliders[i] == c) return true;
    return false;
}

void refreshFromNode(Collision3D* cn, Node3D* n) {
    cn->collider.owner = n;
    const Vector3 wp = n->GetWorldPosition3D();
    cn->collider.worldPos = wp;
    cn->collider.worldScale = Vector3(n->transform.scale.x, n->transform.scale.y, n->transform.scale.z);
}

int gather(Cand* out, int max, bool includeTriggers, int layerMask, const Node3D* ignore) {
    int n = 0;
    CollisionWorld& cw = GetCollisionWorld();
    for (int i = 0; i < cw.count && n < max; i++) {
        Collider* c = cw.colliders[i];
        if (!c || !c->enabled || (!includeTriggers && c->isTrigger)) continue;
        if (!((layerMask >> (c->layer & 31)) & 1)) continue;
        Node3D* node = c->owner;
        if ((node && node->inactive) || (ignore && node && isPartOf(node, ignore))) continue;
        if (node) if (Collision3D* cn = as<Collision3D>(node)) if (&cn->collider == c) refreshFromNode(cn, node);
        out[n++] = {c, node};
    }
    for (int i = 0; i < gNodeCount && n < max; i++) {
        Node3D* node = gNodes[i];
        Collision3D* cn = as<Collision3D>(node);
        if (!cn || !cn->hasCollider || node->inactive || (ignore && isPartOf(node, ignore))) continue;
        Collider* c = &cn->collider;
        if (c->shape == ColliderShape::Mesh) continue;           // MeshCollider3D: its triangles are tested by rayMeshNode, not as a box
        if (!c->enabled || (!includeTriggers && c->isTrigger) || isRegistered(c)) continue;
        if (!((layerMask >> (c->layer & 31)) & 1)) continue;
        refreshFromNode(cn, node);
        out[n++] = {c, node};
    }
    return n;
}

Vector3 boxNormal(const Bounds& b, const Vector3& p) {
    Vector3 d = p - b.center;
    float ax = b.extents.x > 1e-6f ? fabsf(d.x) / b.extents.x : 0.f;
    float ay = b.extents.y > 1e-6f ? fabsf(d.y) / b.extents.y : 0.f;
    float az = b.extents.z > 1e-6f ? fabsf(d.z) / b.extents.z : 0.f;
    if (ax >= ay && ax >= az) return Vector3(d.x < 0 ? -1.f : 1.f, 0, 0);
    if (ay >= az)             return Vector3(0, d.y < 0 ? -1.f : 1.f, 0);
    return Vector3(0, 0, d.z < 0 ? -1.f : 1.f);
}

bool raySphere(const Vector3& o, const Vector3& d, const Vector3& ctr, float r, float maxDist, float& t, Vector3& n) {
    Vector3 oc = o - ctr;
    float b = Vector3::Dot(oc, d), cc = Vector3::Dot(oc, oc) - r * r, h = b * b - cc;
    if (h < 0.f) return false;
    float sq = sqrtf(h);
    float t0 = -b - sq;
    if (-b + sq < 0.f) return false;              // the whole sphere is BEHIND the ray: no hit (clamping this to 0 made a shape behind the origin 'hit' forever)
    if (t0 < 0.f) t0 = 0.f;                       // the ray starts inside
    if (t0 > maxDist) return false;
    t = t0;
    Vector3 p = o + d * t, v = p - ctr;
    float l = v.Magnitude();
    n = l > 1e-6f ? v * (1.f / l) : Vector3::Up();
    return true;
}

// Ray vs capsule (segment p0-p1, radius r)
bool rayCapsule(const Vector3& o, const Vector3& d, const Vector3& p0, const Vector3& p1, float r, float maxDist, float& t, Vector3& n) {
    Vector3 ba = p1 - p0, oa = o - p0;
    float baba = Vector3::Dot(ba, ba);
    if (baba < 1e-9f) return raySphere(o, d, p0, r, maxDist, t, n);
    float bard = Vector3::Dot(ba, d), baoa = Vector3::Dot(ba, oa), rdoa = Vector3::Dot(d, oa), oaoa = Vector3::Dot(oa, oa);
    float a = baba - bard * bard;
    float b = baba * rdoa - baoa * bard;
    float c = baba * oaoa - baoa * baoa - r * r * baba;
    if (a > 1e-9f) {
        float h = b * b - a * c;
        if (h >= 0.f) {
            const float sh = sqrtf(h);
            float tt = (-b - sh) / a;
            if (tt < 0.f && (-b + sh) / a >= 0.f && baoa > 0.f && baoa < baba) tt = 0.f;   // the origin is inside the cylinder part
            float y = baoa + tt * bard;
            if (tt >= 0.f && y > 0.f && y < baba && tt <= maxDist) {                       // a root behind the origin is not a hit
                t = tt;
                Vector3 p = o + d * t;
                float s = Vector3::Dot(p - p0, ba) / baba;
                Vector3 ax = p0 + ba * s, v = p - ax; float l = v.Magnitude();
                n = l > 1e-6f ? v * (1.f / l) : Vector3::Up();
                return true;
            }
        }
    }
    // end caps
    float ta, tb; Vector3 na, nb;
    bool ha = raySphere(o, d, p0, r, maxDist, ta, na), hb = raySphere(o, d, p1, r, maxDist, tb, nb);
    if (!ha && !hb) return false;
    if (ha && (!hb || ta <= tb)) { t = ta; n = na; } else { t = tb; n = nb; }
    return true;
}

// Ray vs one collider, the collider grown by `grow` (the cast's own size)
bool rayCollider(const Collider& c, const Vector3& o, const Vector3& d, float maxDist, float grow, Vector3 growBox, float& t, Vector3& n) {
    switch (c.shape) {
    case ColliderShape::Sphere:
        return raySphere(o, d, c.worldPos + c.center, c.radius + grow, maxDist, t, n);
    case ColliderShape::Capsule: {
        Vector3 p0, p1; c.GetCapsulePoints(p0, p1);
        return rayCapsule(o, d, p0, p1, c.radius + grow, maxDist, t, n);
    }
    default: {
        Bounds b = c.GetBounds();
        b.Expand(growBox * 2.f);
        float tt;
        if (!b.IntersectRay(o, d, maxDist, &tt)) return false;
        t = tt; n = boxNormal(b, o + d * tt);
        return true;
    }
    }
}

// A ray against the world's collision triangles: the SAME world-space triangles characters collide with (full model matrix), found
// through the spatial grid. The ray is cut into short pieces; each piece looks only at the triangles near it, and the search stops at
// the first piece that holds the nearest hit, so a shot never looks at the far side of the level, nor at a mesh's distant triangles.
bool rayWorldTris(const Vector3& o, const Vector3& d, float maxDist, const Node3D* ignore, float& tBest, Vector3& nBest, const Node3D*& nodeBest) {
    constexpr float kPiece = 12.f;
    static int idx[MAX_NEAR_TRIS];
    bool any = false; float best = maxDist;
    for (float t0 = 0.f; t0 < best; t0 += kPiece) {
        const float t1 = fminf(t0 + kPiece, best);
        const Vector3 p0 = o + d * t0, p1 = o + d * t1;
        const int n = worldTrisInBox(fminf(p0.x, p1.x) - 0.02f, fminf(p0.y, p1.y) - 0.02f, fminf(p0.z, p1.z) - 0.02f,
                                     fmaxf(p0.x, p1.x) + 0.02f, fmaxf(p0.y, p1.y) + 0.02f, fmaxf(p0.z, p1.z) + 0.02f, idx, MAX_NEAR_TRIS);
        for (int k = 0; k < n; k++) {
            const int ti = idx[k];
            const ColNodeAABB& nb = gColNodeAABBs[gTriChunk[ti]];
            if (ignore && nb.node && isPartOf(const_cast<Node3D*>(nb.node), const_cast<Node3D*>(ignore))) continue;
            const ColTri& tri = gCachedWorldTris[ti];
            const Vector3 e1 = tri.b - tri.a, e2 = tri.c - tri.a, h = Vector3::Cross(d, e2);
            const float a2 = Vector3::Dot(e1, h);
            if (fabsf(a2) < 1e-9f) continue;                  // parallel; both faces count (a bullet cannot pass through from behind)
            const float f = 1.f / a2; const Vector3 sv = o - tri.a;
            const float u = f * Vector3::Dot(sv, h); if (u < 0.f || u > 1.f) continue;
            const Vector3 qv = Vector3::Cross(sv, e1);
            const float v = f * Vector3::Dot(d, qv); if (v < 0.f || u + v > 1.f) continue;
            const float th = f * Vector3::Dot(e2, qv);
            if (th >= 0.f && th <= best) {
                best = th; any = true; nodeBest = nb.node;
                Vector3 nn = Vector3::Cross(e1, e2); const float l = nn.Magnitude();
                nBest = l > 1e-9f ? nn * (1.f / l) : Vector3::Up();
                if (Vector3::Dot(nBest, d) > 0.f) nBest = nBest * -1.f;
            }
        }
        if (any && best <= t1) break;                         // nothing further along the ray can be nearer
    }
    if (any) tBest = best;
    return any;
}

bool castCore(const Vector3& o, const Vector3& d0, float maxDist, float grow, const Vector3& growBox, PhysicsHit* out, int max,
              int layerMask, const Node3D* ignore, bool all, bool includeTriggers = false)
{
    int found = 0;
    if (maxDist <= 0.f || max <= 0) return false;
    float dl = d0.Magnitude(); if (dl < 1e-9f) return false;
    const Vector3 d = d0 * (1.f / dl);
    Cand cand[MAX_CAND];
    int nc = gather(cand, MAX_CAND, includeTriggers, layerMask, ignore);
    float best = maxDist;
    for (int i = 0; i < nc; i++) {
        float t; Vector3 n;
        if (!rayCollider(*cand[i].c, o, d, all ? maxDist : best, grow, growBox, t, n)) continue;
        if (all) {
            if (found < max) { out[found++] = {true, o + d * t, n, t, cand[i].node}; }
        } else if (t < best || found == 0) {
            best = t; found = 1; out[0] = {true, o + d * t, n, t, cand[i].node};
        }
    }
    {
        float t; Vector3 n; const Node3D* wn = nullptr;
        if (rayWorldTris(o, d, all ? maxDist : best, ignore, t, n, wn)) {
            Node3D* nodeHit = const_cast<Node3D*>(wn);
            if (all) { if (found < max) out[found++] = {true, o + d * t, n, t, nodeHit}; }
            else if (t < best || found == 0) { best = t; found = 1; out[0] = {true, o + d * t, n, t, nodeHit}; }
        }
    }
    if (all) std::sort(out, out + found, [](const PhysicsHit& a, const PhysicsHit& b) { return a.distance < b.distance; });
    return found > 0;
}

}  // namespace

bool physRaycast(const Vector3& o, const Vector3& d, float maxDist, PhysicsHit& h, int layerMask, Node3D* ignore, bool includeTriggers) {
    h = PhysicsHit();
    return castCore(o, d, maxDist, 0.f, Vector3::Zero(), &h, 1, layerMask, ignore, false, includeTriggers);
}
int physRaycastAll(const Vector3& o, const Vector3& d, float maxDist, PhysicsHit* out, int max, int layerMask, Node3D* ignore) {
    if (!castCore(o, d, maxDist, 0.f, Vector3::Zero(), out, max, layerMask, ignore, true)) return 0;
    int n = 0; while (n < max && out[n].valid) n++;
    return n;
}
bool physSphereCast(const Vector3& o, float radius, const Vector3& d, float maxDist, PhysicsHit& h, int layerMask, Node3D* ignore) {
    h = PhysicsHit();
    return castCore(o, d, maxDist, radius, Vector3(radius, radius, radius), &h, 1, layerMask, ignore, false);
}
bool physBoxCast(const Vector3& center, const Vector3& half, const Vector3& d, float maxDist, PhysicsHit& h, int layerMask, Node3D* ignore) {
    h = PhysicsHit();
    float g = std::max(half.x, std::max(half.y, half.z));
    return castCore(center, d, maxDist, g, half, &h, 1, layerMask, ignore, false);
}

static bool sphereTouches(const Collider& c, const Vector3& ctr, float r) {
    if (c.shape == ColliderShape::Box || c.shape == ColliderShape::Mesh) return c.GetBounds().SqrDistance(ctr) <= r * r;
    Vector3 p = c.ClosestPoint(ctr);
    return (p - ctr).SqrMagnitude() <= r * r || (ctr - (c.worldPos + c.center)).SqrMagnitude() < 1e-8f;
}
bool physCheckSphere(const Vector3& ctr, float r, int layerMask, Node3D* ignore) {
    Cand cand[MAX_CAND]; int n = gather(cand, MAX_CAND, false, layerMask, ignore);
    for (int i = 0; i < n; i++) if (sphereTouches(*cand[i].c, ctr, r)) return true;
    return false;
}
bool physCheckBox(const Vector3& ctr, const Vector3& half, int layerMask, Node3D* ignore) {
    Bounds q(ctr, half * 2.f);
    Cand cand[MAX_CAND]; int n = gather(cand, MAX_CAND, false, layerMask, ignore);
    for (int i = 0; i < n; i++) if (cand[i].c->GetBounds().Intersects(q)) return true;
    return false;
}
int physOverlapSphere(const Vector3& ctr, float r, Node3D** out, int max, int layerMask, Node3D* ignore) {
    Cand cand[MAX_CAND]; int n = gather(cand, MAX_CAND, true, layerMask, ignore), k = 0;
    for (int i = 0; i < n && k < max; i++) if (cand[i].node && sphereTouches(*cand[i].c, ctr, r)) out[k++] = cand[i].node;
    return k;
}
int physOverlapBox(const Vector3& ctr, const Vector3& half, Node3D** out, int max, int layerMask, Node3D* ignore) {
    Bounds q(ctr, half * 2.f);
    Cand cand[MAX_CAND]; int n = gather(cand, MAX_CAND, true, layerMask, ignore), k = 0;
    for (int i = 0; i < n && k < max; i++) if (cand[i].node && cand[i].c->GetBounds().Intersects(q)) out[k++] = cand[i].node;
    return k;
}

// -----------------------------------------------------------------------------
// Segment cast for bullets: the nearest of
//   (1) world: colliders + solid meshes (a ray over the segment),
//   (2) a character's hitbox colliders (head sphere / body capsule attached to its bones): the nearest one touched.
// `owner` is the shooter: skipped, and its team decides who is hostile (null = the local player's team).
// -----------------------------------------------------------------------------
// true if `n` is `root` or hangs below it (weapon in the hand, camera rig, attachments): walks the parent links

// ── Projectile sweep ─────────────────────────────────────────────────────────────────────────────────────────────────────────
// The path of a moving node (a bullet) from a to b, as a sphere of `radius`: the NEAREST thing it touches, either a world triangle or the
// collider of any other node (a character's capsule and the colliders on its bones included, all in world space through colliderWorld).
// A collider the sweep starts inside of (within kInside) is skipped: a bullet that was let through a body does not hit it again.
static bool nearSegment(const Vector3& p, const Vector3& s0, const Vector3& s1, float r) {
    const Vector3 d = s1 - s0; const float l2 = Vector3::Dot(d, d);
    float t = l2 > 1e-9f ? Vector3::Dot(p - s0, d) / l2 : 0.f; t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
    return (p - (s0 + d * t)).SqrMagnitude() < r * r;
}

bool projectileSweep(Node3D* self, const Vector3& a, const Vector3& b, float radius, Node3D*& hitNode, Vector3& point, Vector3& normal) {
    constexpr float kInside = 0.05f;
    const Vector3 dv = b - a; const float len = dv.Magnitude();
    if (len < 1e-6f) return false;
    const Vector3 dir = dv * (1.f / len);
    float best = len; bool any = false;

    {   // the world's mesh colliders: only the triangles near the path (spatial grid)
        float t = 0.f; Vector3 n; const Node3D* wn = nullptr;
        if (rayWorldTris(a, dir, len, self, t, n, wn)) { best = t; any = true; hitNode = const_cast<Node3D*>(wn); normal = n; }
    }

    const Collision3D* me = as<Collision3D>(self);
    for (int ni = 0; ni < gNodeCount; ni++) {
        Node3D* n = gNodes[ni];
        const Collision3D* oc = as<Collision3D>(n);
        if (!oc || n == self || !oc->hasCollider || !oc->collider.enabled || n->inactive || oc->collider.shape == ColliderShape::Mesh) continue;
        if (isPartOf(n, self) || isPartOf(self, n)) continue;
        if (me && (!((me->collider.mask >> (oc->collider.layer & 31)) & 1) || !((oc->collider.mask >> (me->collider.layer & 31)) & 1))) continue;
        ColliderWorld w;
        if (!colliderWorld(n, false, 1.f, w)) continue;
        float t = 0.f; Vector3 nrm; bool got = false;
        if (w.shape == ColliderShape::Sphere) {
            const float R = w.radius + radius;
            if ((a - w.a).SqrMagnitude() < (R + kInside) * (R + kInside)) continue;
            got = raySphere(a, dir, w.a, R, best, t, nrm);
        } else if (w.shape == ColliderShape::Capsule) {
            const float R = w.radius + radius;
            if (nearSegment(a, w.a, w.b, R + kInside)) continue;
            got = rayCapsule(a, dir, w.a, w.b, R, best, t, nrm);
        } else {                                              // box: slab test against the AABB grown by the bullet's radius
            const Vector3 mn = w.boxMin - Vector3(radius, radius, radius), mx = w.boxMax + Vector3(radius, radius, radius);
            if (a.x > mn.x - kInside && a.x < mx.x + kInside && a.y > mn.y - kInside && a.y < mx.y + kInside && a.z > mn.z - kInside && a.z < mx.z + kInside) continue;
            float t0 = 0.f, t1 = best; Vector3 en = Vector3::Up(); bool miss = false;
            const float o[3] = {a.x, a.y, a.z}, d[3] = {dir.x, dir.y, dir.z}, lo[3] = {mn.x, mn.y, mn.z}, hi[3] = {mx.x, mx.y, mx.z};
            for (int k = 0; k < 3 && !miss; k++) {
                if (fabsf(d[k]) < 1e-9f) { if (o[k] < lo[k] || o[k] > hi[k]) miss = true; continue; }
                float ta = (lo[k] - o[k]) / d[k], tb = (hi[k] - o[k]) / d[k]; float sgn = -1.f;
                if (ta > tb) { std::swap(ta, tb); sgn = 1.f; }
                if (ta > t0) { t0 = ta; en = Vector3(k == 0 ? sgn : 0.f, k == 1 ? sgn : 0.f, k == 2 ? sgn : 0.f); }
                t1 = fminf(t1, tb);
                if (t0 > t1) miss = true;
            }
            if (!miss) { got = true; t = t0; nrm = en; }
        }
        if (got && t < best) { best = t; any = true; hitNode = n; normal = nrm; }
    }
    if (!any) return false;
    point = a + dir * best;
    return true;
}

}  // namespace TDWorld
