// =============================================================================
// world/ContactEvents.cpp  -  OnCollisionEnter / Stay / Exit and OnTriggerEnter / Stay / Exit
// =============================================================================
// Each fixed step every pair of enabled colliders is tested; a pair that overlaps is "in contact". A pair that was not
// in contact last step raises Enter on both nodes, one that still is raises Stay, one that stopped raises Exit.
//   * if either collider is a trigger the events are Trigger*, otherwise Collision*;
//   * layers: a pair is only tested when each collider's mask has the other's layer set;
//   * two nodes that cannot move (static, not simulated, not a character, not moved by a script) are never tested.
// The receiver gets a CollisionInfo whose `other` is the node it touched.
// =============================================================================
#include "world/WorldInternal.h"
#include <vector>

namespace TDWorld {

static ContactCallback gContactCb = nullptr;
void setContactCallback(ContactCallback cb) { gContactCb = cb; }

namespace {

struct Pair { Node3D* a; Node3D* b; bool trigger; bool seen; CollisionInfo ia, ib; };
std::vector<Pair> gPairs;

struct Ev { ContactEventKind kind; Node3D* receiver; CollisionInfo info; };

// closest points between segments p1-q1 and p2-q2 (Ericson, Real-Time Collision Detection)
void closestSegSeg(const Vector3& p1, const Vector3& q1, const Vector3& p2, const Vector3& q2, Vector3& c1, Vector3& c2) {
    Vector3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    float a = Vector3::Dot(d1, d1), e = Vector3::Dot(d2, d2), f = Vector3::Dot(d2, r), s, t;
    auto cl = [](float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); };
    if (a <= 1e-9f && e <= 1e-9f) { c1 = p1; c2 = p2; return; }
    if (a <= 1e-9f) { s = 0.f; t = cl(f / e); }
    else {
        float c = Vector3::Dot(d1, r);
        if (e <= 1e-9f) { t = 0.f; s = cl(-c / a); }
        else {
            float b = Vector3::Dot(d1, d2), den = a * e - b * b;
            s = den > 1e-9f ? cl((b * f - c * e) / den) : 0.f;
            t = (b * s + f) / e;
            if (t < 0.f) { t = 0.f; s = cl(-c / a); } else if (t > 1.f) { t = 1.f; s = cl((b - c) / a); }
        }
    }
    c1 = p1 + d1 * s; c2 = p2 + d2 * t;
}

// Shapes in WORLD space (ColliderShapes.cpp: a collider on a bone follows the bone), so every test below sees what is really there
bool isRound(const ColliderWorld& w) { return w.shape == ColliderShape::Sphere || w.shape == ColliderShape::Capsule; }
void core(const ColliderWorld& w, Vector3& p0, Vector3& p1) { p0 = w.a; p1 = (w.shape == ColliderShape::Capsule) ? w.b : w.a; }
Vector3 clampToBox(const ColliderWorld& b, const Vector3& p) {
    return Vector3(fminf(fmaxf(p.x, b.boxMin.x), b.boxMax.x), fminf(fmaxf(p.y, b.boxMin.y), b.boxMax.y), fminf(fmaxf(p.z, b.boxMin.z), b.boxMax.z));
}
bool boxesOverlap(const ColliderWorld& a, const ColliderWorld& b) {
    return a.boxMin.x <= b.boxMax.x && a.boxMax.x >= b.boxMin.x && a.boxMin.y <= b.boxMax.y && a.boxMax.y >= b.boxMin.y && a.boxMin.z <= b.boxMax.z && a.boxMax.z >= b.boxMin.z;
}
// the world-space AABB of any shape (the broad phase)
void boundsOf(const ColliderWorld& w, Vector3& mn, Vector3& mx) {
    if (!isRound(w)) { mn = w.boxMin; mx = w.boxMax; return; }
    Vector3 p0, p1; core(w, p0, p1);
    mn = Vector3(fminf(p0.x, p1.x) - w.radius, fminf(p0.y, p1.y) - w.radius, fminf(p0.z, p1.z) - w.radius);
    mx = Vector3(fmaxf(p0.x, p1.x) + w.radius, fmaxf(p0.y, p1.y) + w.radius, fmaxf(p0.z, p1.z) + w.radius);
}

// round (A) vs box (B): normalOnA points from B toward A
bool roundVsBox(const ColliderWorld& A, const ColliderWorld& B, Vector3& point, Vector3& nA) {
    Vector3 p0, p1; core(A, p0, p1);
    float best = 1e30f; Vector3 bestP = p0, bestQ = clampToBox(B, p0);
    const int N = 6;
    for (int i = 0; i < N; i++) {
        Vector3 p = p0 + (p1 - p0) * (N > 1 ? (float)i / (N - 1) : 0.f);
        Vector3 q = clampToBox(B, p);
        float d2 = (p - q).SqrMagnitude();
        if (d2 < best) { best = d2; bestP = p; bestQ = q; }
    }
    float d = sqrtf(best);
    if (d >= A.radius) return false;
    if (d > 1e-5f) nA = (bestP - bestQ) * (1.f / d);
    else {                                           // the axis point is inside the box: leave through the nearest face
        const Vector3 c = (B.boxMin + B.boxMax) * 0.5f, e = (B.boxMax - B.boxMin) * 0.5f;
        Vector3 v = bestP - c;
        float ex = e.x - fabsf(v.x), ey = e.y - fabsf(v.y), ez = e.z - fabsf(v.z);
        if (ex <= ey && ex <= ez) nA = Vector3(v.x < 0 ? -1.f : 1.f, 0, 0);
        else if (ey <= ez)        nA = Vector3(0, v.y < 0 ? -1.f : 1.f, 0);
        else                      nA = Vector3(0, 0, v.z < 0 ? -1.f : 1.f);
    }
    point = bestQ;
    return true;
}

bool overlapPair(const ColliderWorld& A, const ColliderWorld& B, Vector3& point, Vector3& nA) {
    const bool ra = isRound(A), rb = isRound(B);
    if (ra && rb) {
        Vector3 a0, a1, b0, b1, c1, c2; core(A, a0, a1); core(B, b0, b1);
        closestSegSeg(a0, a1, b0, b1, c1, c2);
        Vector3 d = c1 - c2; float l = d.Magnitude();
        if (l >= A.radius + B.radius) return false;
        nA = l > 1e-6f ? d * (1.f / l) : Vector3::Up();
        point = c2 + nA * B.radius;
        return true;
    }
    if (ra)  return roundVsBox(A, B, point, nA);
    if (rb) { Vector3 nB; if (!roundVsBox(B, A, point, nB)) return false; nA = nB * -1.f; return true; }
    if (!boxesOverlap(A, B)) return false;               // box vs box
    const Vector3 ca = (A.boxMin + A.boxMax) * 0.5f, cb = (B.boxMin + B.boxMax) * 0.5f, ea = (A.boxMax - A.boxMin) * 0.5f, eb = (B.boxMax - B.boxMin) * 0.5f;
    Vector3 d = ca - cb;
    float px = ea.x + eb.x - fabsf(d.x), py = ea.y + eb.y - fabsf(d.y), pz = ea.z + eb.z - fabsf(d.z);
    if (px <= py && px <= pz) nA = Vector3(d.x < 0 ? -1.f : 1.f, 0, 0);
    else if (py <= pz)        nA = Vector3(0, d.y < 0 ? -1.f : 1.f, 0);
    else                      nA = Vector3(0, 0, d.z < 0 ? -1.f : 1.f);
    point = clampToBox(B, ca);
    return true;
}

bool sameBody(Node3D* a, Node3D* b) {                    // a collider on a bone belongs to its character: no contact with its own parts
    for (Node3D* n = a; n; n = n->parentId >= 0 ? findNodeById(n->parentId) : nullptr) if (n == b) return true;
    for (Node3D* n = b; n; n = n->parentId >= 0 ? findNodeById(n->parentId) : nullptr) if (n == a) return true;
    return false;
}

}  // namespace

void updateContactEvents(float dt) {
    if (!gContactCb) { gPairs.clear(); return; }
    if (dt <= 1e-6f) dt = FIXED_TIMESTEP;

    struct Item { Node3D* n; Collision3D* c; Vector3 vel; bool mover; ColliderWorld w; Vector3 mn, mx; };
    Item items[256]; int ni = 0;
    for (int i = 0; i < gNodeCount && ni < 256; i++) {
        Node3D* n = gNodes[i];
        Collision3D* c = as<Collision3D>(n);
        if (!c || !c->hasCollider || !c->collider.enabled || n->inactive) continue;
        if (c->projectile) continue;                              // a swept mover (a bullet): its hits are raised by the sweep itself (RigidBodies.cpp)
        if (c->collider.shape == ColliderShape::Mesh) continue;   // MeshCollider3D is static level geometry, not a contact-event body
        const Vector3 wp = n->GetWorldPosition3D();
        c->collider.owner = n;
        c->collider.worldPos = wp;
        c->collider.worldScale = Vector3(n->transform.scale.x, n->transform.scale.y, n->transform.scale.z);
        ColliderWorld cw;
        if (!colliderWorld(n, false, 1.f, cw)) continue;          // a bone collider whose bone is not there (yet)
        Vector3 vel = Vector3::Zero();
        if (const Character3D* ch = as<Character3D>(n)) vel = c->lastWorldPosValid ? (wp - c->lastWorldPos) * (1.f / dt) : ch->velocity;
        else if (c->simulated) vel = c->velocity;
        else if (c->lastWorldPosValid) vel = (wp - c->lastWorldPos) * (1.f / dt);
        c->lastWorldPos = wp; c->lastWorldPosValid = true;
        Item it{n, c, vel, c->is<Character3D>() || c->simulated || vel.SqrMagnitude() > 1e-6f, cw, Vector3::Zero(), Vector3::Zero()};
        boundsOf(cw, it.mn, it.mx);
        items[ni++] = it;
    }

    for (Pair& p : gPairs) p.seen = false;
    std::vector<Ev> events;

    for (int i = 0; i < ni; i++) for (int j = i + 1; j < ni; j++) {
        const Item& A = items[i]; const Item& B = items[j];
        if (!A.mover && !B.mover) continue;
        const Collider& ca = A.c->collider; const Collider& cb = B.c->collider;
        if (!((ca.mask >> (cb.layer & 31)) & 1) || !((cb.mask >> (ca.layer & 31)) & 1)) continue;
        if (sameBody(A.n, B.n)) continue;
        if (A.mx.x < B.mn.x || A.mn.x > B.mx.x || A.mx.y < B.mn.y || A.mn.y > B.mx.y || A.mx.z < B.mn.z || A.mn.z > B.mx.z) continue;   // broad phase
        Vector3 point, nA;
        if (!overlapPair(A.w, B.w, point, nA)) continue;

        const bool trig = ca.isTrigger || cb.isTrigger;
        const Vector3 rel = A.vel - B.vel;
        const float imp = fabsf(Vector3::Dot(rel, nA)) * (A.c->mass < B.c->mass ? A.c->mass : B.c->mass);

        Pair* pr = nullptr;
        for (Pair& q : gPairs) if (q.a == A.n && q.b == B.n) { pr = &q; break; }
        const bool fresh = !pr;
        if (fresh) { gPairs.push_back({A.n, B.n, trig, true, {}, {}}); pr = &gPairs.back(); }
        pr->seen = true; pr->trigger = trig;
        // normals point away from the thing each node touched: A's from B toward A (nA), B's the opposite
        pr->ia = {B.n, point, nA,        rel,        imp};
        pr->ib = {A.n, point, nA * -1.f, rel * -1.f, imp};
        const ContactEventKind k = fresh ? (trig ? ContactEventKind::TriggerEnter : ContactEventKind::CollisionEnter)
                                         : (trig ? ContactEventKind::TriggerStay  : ContactEventKind::CollisionStay);
        events.push_back({k, A.n, pr->ia});
        events.push_back({k, B.n, pr->ib});
    }
    for (size_t i = 0; i < gPairs.size();) {
        Pair& p = gPairs[i];
        if (p.seen) { i++; continue; }
        const ContactEventKind k = p.trigger ? ContactEventKind::TriggerExit : ContactEventKind::CollisionExit;
        events.push_back({k, p.a, p.ia});
        events.push_back({k, p.b, p.ib});
        gPairs.erase(gPairs.begin() + (long)i);
    }
    // dispatch last: a script may create or destroy nodes while it handles an event
    for (const Ev& e : events) gContactCb(e.kind, e.receiver, e.info);
}

// A swept mover (a bullet) reached something: raise the Enter event on both nodes (Trigger* when either collider is a trigger, else Collision*)
void dispatchSweepHit(Node3D* mover, Node3D* other, const Vector3& point, const Vector3& normal, const Vector3& moverVel) {
    if (!gContactCb || !mover || !other) return;
    const Collision3D* cm = as<Collision3D>(mover);
    const float imp = moverVel.Magnitude() * (cm ? cm->mass : 1.f);
    const CollisionInfo ia = {other, point, normal, moverVel, imp};
    const CollisionInfo ib = {mover, point, normal * -1.f, moverVel * -1.f, imp};
    gContactCb(ContactEventKind::CollisionEnter, mover, ia);          // always OnCollisionEnter: a swept hit is a collision for both nodes,
    gContactCb(ContactEventKind::CollisionEnter, other, ib);          // even when the thing it touched is a trigger volume (a collider on a bone)
}

void resetContactEvents() { gPairs.clear(); }   // no Exit events for pairs of a scene that no longer exists

}  // namespace TDWorld
