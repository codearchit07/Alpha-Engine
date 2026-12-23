#pragma once
// world/Collider.h -- collision registry + query engine (CollisionWorld, Physics::). The data types (Collider, PhysicsBody, Bounds ...)
// live in nodes/ColliderData.h and are included here, so every existing include of world/Collider.h sees the same declarations.
#include "nodes/ColliderData.h"

namespace TDWorld {

// ─────────────────────────────────────────────────────────────────────────────
// Contact (internal)
// ─────────────────────────────────────────────────────────────────────────────
struct Contact {
    Vector3   normal;
    float     depth;
    Collider* collider = nullptr;
};

// ─────────────────────────────────────────────────────────────────────────────
// CollisionWorld — singleton physics registry + query engine
// ─────────────────────────────────────────────────────────────────────────────
// Layers (see world/Layers.h): two colliders interact only when each one's mask has the other's layer. A null collider = no filter.
inline bool collidersInteract(const Collider* a, const Collider* b) {
    return !a || !b || ((((unsigned)a->mask >> (b->layer & 31)) & 1u) && (((unsigned)b->mask >> (a->layer & 31)) & 1u));
}

// Adds a contact to a fixed-size list. When the list is full the SHALLOWEST contact makes room for a deeper one, so which contacts are
// kept never depends on the order the geometry was visited in.
inline void PushAddContact(Contact* out, int& n, int maxOut, const Vector3& normal, float depth) {
    if (n < maxOut) { out[n++] = { normal, depth, nullptr }; return; }
    int lo = 0;
    for (int i = 1; i < n; i++) if (out[i].depth < out[lo].depth) lo = i;
    if (depth > out[lo].depth) out[lo] = { normal, depth, nullptr };
}

// ONE stable penetration correction for a whole pose. `c` = every contact the capsule has right now (unit normal pointing out of the
// surface, penetration depth). Pushing out of each contact in turn, re-testing the capsule after every push, is what makes a character
// jitter on a sharp or asymmetric corner: each push moves it into the next contact's reach, and the order the triangles were visited in
// picks the winner. Here every contact is fixed for the whole solve and they are answered together:
//   * a wall contact only ever pushes horizontally (its depth is rescaled to match); a floor or ceiling contact pushes along its normal,
//   * the contacts are taken deepest first, so the displacement starts along the dominant surface and the rest only add what is still missing,
//   * the result is the single displacement that clears all of them at once (projection onto the intersection of the half-spaces),
//   * contacts that can not all be cleared (squeezed between two surfaces that face each other) get the depth-weighted average instead: small
//     and stable, never a growing back-and-forth,
//   * its length is capped at maxLen; a deeper overlap is finished by the next call.
// *outNormal = the normal callers use for "am I standing on something": the deepest floor-like contact, else the deepest contact.
inline Vector3 SolvePushOut(const Contact* c, int n, float maxLen, Vector3* outNormal = nullptr)
{
    if (outNormal) *outNormal = Vector3::Zero();
    if (n <= 0) return Vector3::Zero();
    struct K { Vector3 n; float d; };
    static K ks[MAX_CONTACTS_WLD];
    int m = 0;
    float bestFloor = 0.f, bestAny = 0.f;
    for (int i = 0; i < n && m < MAX_CONTACTS_WLD; i++) {
        const Vector3& nr = c[i].normal; const float dp = c[i].depth;
        if (dp > bestAny) { bestAny = dp; if (outNormal && bestFloor <= 0.f) *outNormal = nr; }
        if (nr.y > 0.65f && dp > bestFloor) { bestFloor = dp; if (outNormal) *outNormal = nr; }
        if (fabsf(nr.y) > 0.65f) { ks[m++] = { nr, dp }; continue; }
        const float nxz = sqrtf(nr.x * nr.x + nr.z * nr.z);
        if (nxz < 1e-4f) continue;
        ks[m++] = { Vector3(nr.x / nxz, 0.f, nr.z / nxz), dp / nxz };
    }
    for (int i = 1; i < m; i++) { const K t = ks[i]; int j = i - 1; while (j >= 0 && ks[j].d < t.d) { ks[j + 1] = ks[j]; j--; } ks[j + 1] = t; }

    Vector3 d = Vector3::Zero();
    for (int it = 0; it < 8; it++) {
        bool moved = false;
        for (int i = 0; i < m; i++) {
            const float viol = ks[i].d - Vector3::Dot(ks[i].n, d);
            if (viol > 1e-5f) { d = d + ks[i].n * viol; moved = true; }
        }
        if (!moved) break;
    }
    float worst = 0.f;                                          // is anything still penetrated? then the contacts contradict each other
    for (int i = 0; i < m; i++) worst = fmaxf(worst, ks[i].d - Vector3::Dot(ks[i].n, d));
    if (worst > 0.25f * (m > 0 ? ks[0].d : 0.f) + 1e-4f) {
        Vector3 avg = Vector3::Zero();
        for (int i = 0; i < m; i++) avg = avg + ks[i].n * ks[i].d;
        d = avg * (1.f / (float)m);
    }
    const float len = d.Magnitude();
    if (len > maxLen && len > 1e-9f) d = d * (maxLen / len);
    return d;
}

struct CollisionWorld {
    Collider* colliders[MAX_COLLIDERS_REG];
    int       count = 0;

    void Register  (Collider* c) {
        if (!c||count>=MAX_COLLIDERS_REG) return;
        for (int i=0;i<count;i++) if (colliders[i]==c) return;
        colliders[count++]=c;
    }
    void Unregister(Collider* c) {
        for (int i=0;i<count;i++)
            if (colliders[i]==c) { colliders[i]=colliders[--count]; return; }
    }
    void Clear() { count=0; }

    // ── Raycast ─────────────────────────────────────────────────────────────
    bool Raycast(const Vector3& origin, const Vector3& dir,
                 float maxDist, RaycastHit& hit) const
    {
        hit={}; float best=maxDist; bool any=false;
        for (int i=0;i<count;i++) {
            Collider* c=colliders[i];
            if (!c->enabled||c->isTrigger) continue;
            Bounds b=c->GetBounds(); float t;
            if (!b.IntersectRay(origin,dir,best,&t)) continue;
            if (t<best) {
                best=t; hit.distance=t; hit.point=origin+dir*t;
                hit.normal=_approxNormal(hit.point,b); hit.collider=c; hit.valid=true; any=true;
            }
        }
        return any;
    }

    // ── SphereCast ──────────────────────────────────────────────────────────
    bool SphereCast(const Vector3& origin, float radius,
                    const Vector3& dir, float maxDist, RaycastHit& hit) const
    {
        hit={}; float best=maxDist; bool any=false;
        for (int i=0;i<count;i++) {
            Collider* c=colliders[i];
            if (!c->enabled||c->isTrigger) continue;
            Bounds b=c->GetBounds(); b.Expand(radius); float t;
            if (!b.IntersectRay(origin,dir,best,&t)) continue;
            if (t<best) {
                best=t; hit.distance=t; hit.point=origin+dir*t;
                hit.normal=_approxNormal(hit.point,c->GetBounds());
                hit.collider=c; hit.valid=true; any=true;
            }
        }
        return any;
    }

    // ── CapsuleCast ─────────────────────────────────────────────────────────
    bool CapsuleCast(const Vector3& p0, const Vector3& p1, float radius,
                     const Vector3& dir, float maxDist, RaycastHit& hit) const
    {
        hit={}; float best=maxDist; bool any=false;
        Vector3 mid=(p0+p1)*0.5f;
        for (int i=0;i<count;i++) {
            Collider* c=colliders[i];
            if (!c->enabled||c->isTrigger) continue;
            Bounds b=c->GetBounds(); b.Expand(radius); float t;
            if (!b.IntersectRay(mid,dir,best,&t)) continue;
            if (t<best) {
                best=t; hit.distance=t; hit.point=mid+dir*t;
                hit.normal=_approxNormal(hit.point,c->GetBounds());
                hit.collider=c; hit.valid=true; any=true;
            }
        }
        return any;
    }

    // ── BoxCast ─────────────────────────────────────────────────────────────
    bool BoxCast(const Vector3& origin, const Vector3& half,
                 const Vector3& dir, float maxDist, RaycastHit& hit) const
    {
        hit={}; float best=maxDist; bool any=false;
        for (int i=0;i<count;i++) {
            Collider* c=colliders[i];
            if (!c->enabled||c->isTrigger) continue;
            Bounds b=c->GetBounds(); b.Expand(half.x*2.f); float t;
            if (!b.IntersectRay(origin,dir,best,&t)) continue;
            if (t<best) {
                best=t; hit.distance=t; hit.point=origin+dir*t;
                hit.normal=_approxNormal(hit.point,c->GetBounds());
                hit.collider=c; hit.valid=true; any=true;
            }
        }
        return any;
    }

    // ── LineCast ────────────────────────────────────────────────────────────
    bool LineCast(const Vector3& start, const Vector3& end, RaycastHit& hit) const {
        Vector3 d=end-start; float dist=d.Magnitude();
        if (dist<1e-6f) return false;
        return Raycast(start, d*(1.f/dist), dist, hit);
    }

    // ── Check (boolean overlap) ─────────────────────────────────────────────
    bool CheckSphere(const Vector3& c, float r) const {
        Bounds b(c,Vector3(r,r,r)*2.f);
        for (int i=0;i<count;i++) {
            if (!colliders[i]->enabled||colliders[i]->isTrigger) continue;
            if (colliders[i]->GetBounds().Intersects(b)) return true;
        }
        return false;
    }
    bool CheckCapsule(const Vector3& p0, const Vector3& p1, float r) const {
        Vector3 mn=Vector3::Min(p0,p1)-Vector3(r,r,r);
        Vector3 mx=Vector3::Max(p0,p1)+Vector3(r,r,r);
        Bounds b; b.center=(mn+mx)*0.5f; b.extents=(mx-mn)*0.5f;
        for (int i=0;i<count;i++) {
            if (!colliders[i]->enabled||colliders[i]->isTrigger) continue;
            if (colliders[i]->GetBounds().Intersects(b)) return true;
        }
        return false;
    }
    bool CheckBox(const Vector3& c, const Vector3& half) const {
        Bounds b(c,half*2.f);
        for (int i=0;i<count;i++) {
            if (!colliders[i]->enabled||colliders[i]->isTrigger) continue;
            if (colliders[i]->GetBounds().Intersects(b)) return true;
        }
        return false;
    }

    // ── Overlap fill ────────────────────────────────────────────────────────
    int OverlapSphere(const Vector3& c,float r,Collider** res,int max) const {
        Bounds b(c,Vector3(r,r,r)*2.f); int n=0;
        for (int i=0;i<count&&n<max;i++)
            if (colliders[i]->enabled&&colliders[i]->GetBounds().Intersects(b)) res[n++]=colliders[i];
        return n;
    }
    int OverlapCapsule(const Vector3& p0,const Vector3& p1,float r,Collider** res,int max) const {
        Vector3 mn=Vector3::Min(p0,p1)-Vector3(r,r,r);
        Vector3 mx=Vector3::Max(p0,p1)+Vector3(r,r,r);
        Bounds b; b.center=(mn+mx)*0.5f; b.extents=(mx-mn)*0.5f;
        int n=0;
        for (int i=0;i<count&&n<max;i++)
            if (colliders[i]->enabled&&colliders[i]->GetBounds().Intersects(b)) res[n++]=colliders[i];
        return n;
    }
    int OverlapBox(const Vector3& c,const Vector3& half,Collider** res,int max) const {
        Bounds b(c,half*2.f); int n=0;
        for (int i=0;i<count&&n<max;i++)
            if (colliders[i]->enabled&&colliders[i]->GetBounds().Intersects(b)) res[n++]=colliders[i];
        return n;
    }

    // ── Mesh contacts of a capsule pose ─────────────────────────────────────
    // Appends the capsule's contacts with `tris` to out[n..] (unit normal out of the triangle, depth) and returns the new count.
    // Only contacts closer than radius + skin*skinScale count (skinScale 0.5: the sweep leaves a full skin of gap, so resting contact is never
    // "penetrating"; skinScale > 0.5 asks "is there ground / a wall within reach?").
    int GatherMeshContacts(const Vector3& pos, float radius, float height, const ColTri* tris, int triCount,
                           float skinScale, Contact* out, int n, int maxOut) const
    {
        const float rExt = radius + SKIN_WIDTH * skinScale;
        const Vector3 capA = {pos.x, pos.y + radius,          pos.z};
        const Vector3 capB = {pos.x, pos.y + height - radius, pos.z};
        for (int t = 0; t < triCount; t++) {
            Vector3 push;
            if (!_capsuleTriPush(capA, capB, rExt, tris[t], push)) continue;
            const float depth = push.Magnitude();
            if (depth < MIN_DEPTH) continue;
            PushAddContact(out, n, maxOut, push * (1.f / depth), depth);
        }
        return n;
    }

    // Mesh capsule depenetration: every contact of the pose is gathered and answered by ONE displacement (SolvePushOut), up to 3 times for a
    // deep overlap. Returns true if the capsule touched anything; *outNormal = the first pass's dominant contact normal.
    bool ResolveCapsuleVsMesh(Vector3& playerPos, float radius, float height,
                              const ColTri* tris, int triCount,
                              Vector3* outNormal,
                              float maxSlopeAngle = 55.f,
                              float skinScale = 0.5f,
                              int maxPasses = 3)
    {
        (void)maxSlopeAngle;
        if (outNormal) *outNormal=Vector3::Zero();
        if (!tris||triCount==0||radius<=0.f) return false;
        static Contact contacts[MAX_CONTACTS_WLD];
        bool any=false;
        for (int pass=0; pass<maxPasses; ++pass) {
            const int n = GatherMeshContacts(playerPos, radius, height, tris, triCount, skinScale, contacts, 0, MAX_CONTACTS_WLD);
            if (n==0) break;
            Vector3 dominant;
            const Vector3 d = SolvePushOut(contacts, n, radius, &dominant);
            if (!any && outNormal) *outNormal = dominant;
            any = true;
            playerPos = playerPos + d;
            if (d.SqrMagnitude() < 1e-10f) break;
        }
        return any;
    }

    // ── CollideAndSlide — swept capsule move with plane clipping ──────────────
    // Moves the capsule (feet `pos`) by `vel` (one step's displacement) and returns the displacement actually made.
    // The move is a few "bounces": sweep until a surface is touched, stop one skin before it, add that surface's plane to the set hit so far,
    // and continue with the velocity the planes allow. That velocity is always taken from the ORIGINAL velocity, never from the one already
    // deflected by an earlier plane (deflecting a deflection is what crawled a body out of an inside corner along the second face and
    // pushed it back on the next step): it is the closest velocity to the original that moves into none of the planes (_clipToPlanes);
    // in a corner that is the slide along the crease, or none at all.
    //   gravityPass : a hit on a walkable slope stops the move (standing), a steeper one slides down it
    //   lateral     : a wall deflects horizontally only (its plane is its horizontal normal); a walkable slope is followed up or down
    Vector3 CollideAndSlide(const Vector3& pos, const Vector3& vel,
                             float radius, float height,
                             const ColTri* tris, int triCount,
                             bool gravityPass=false, int depth=0,
                             int maxBounces=4, bool isGrounded=false,
                             float maxSlopeAngle=55.f,
                             int* stepsUsed=nullptr)
    {
        (void)depth; (void)isGrounded;
        if (stepsUsed) *stepsUsed = 0;
        const float velMag = vel.Magnitude();
        if (velMag < 1e-8f) return Vector3::Zero();

        constexpr int MAX_PLANES = 5;
        Vector3 planes[MAX_PLANES]; int np = 0;
        Vector3 at = pos, total = Vector3::Zero();
        Vector3 v = vel;                       // the velocity the planes hit so far allow
        float timeLeft = 1.f;                  // fraction of the step still to travel

        // `maxBounces` is the step limit (engine_config.toml [Physics] collisionSteps): every pass of this loop is one resolution step and
        // increments the counter; when the limit is reached the move simply ends where it stands - one skin clear of the last surface it met
        // (never inside it), the unresolved remainder of the velocity is dropped - so hitting the limit can not push the body anywhere new.
        for (int step = 0; step < maxBounces; step++) {
            if (stepsUsed) *stepsUsed = step + 1;
            const Vector3 disp = v * timeLeft;
            const float len = disp.Magnitude();
            if (len < 1e-8f) break;
            const Vector3 dir = disp * (1.f / len);
            const float dist = len + skinReach();

            const Vector3 capA = {at.x, at.y + radius,          at.z};
            const Vector3 capB = {at.x, at.y + height - radius, at.z};

            // The capsule is swept as a column of spheres, no further apart than one radius (a thin ledge or beam between two sample
            // points can never slip through), each one against every triangle exactly (face, edges, corners).
            const float span = capB.y - capA.y;
            int ns = 1;
            if (span > 1e-4f) { ns = (int)ceilf(span / radius) + 1; if (ns > 16) ns = 16; if (ns < 2) ns = 2; }

            // broad phase: the capsule's swept bounds (grown by the radius and the skin)
            const float g = radius + skinReach();
            const float bx0 = fminf(at.x, at.x + disp.x) - g, bx1 = fmaxf(at.x, at.x + disp.x) + g;
            const float by0 = fminf(capA.y, capA.y + disp.y) - g, by1 = fmaxf(capB.y, capB.y + disp.y) + g;
            const float bz0 = fminf(at.z, at.z + disp.z) - g, bz1 = fmaxf(at.z, at.z + disp.z) + g;

            float   bestT = dist;
            Vector3 bestN = Vector3::Zero();
            bool    hitAny = false;
            for (int t = 0; t < triCount; t++) {
                const ColTri& tr = tris[t];
                if (fmaxf(tr.a.x, fmaxf(tr.b.x, tr.c.x)) < bx0 || fminf(tr.a.x, fminf(tr.b.x, tr.c.x)) > bx1) continue;
                if (fmaxf(tr.a.y, fmaxf(tr.b.y, tr.c.y)) < by0 || fminf(tr.a.y, fminf(tr.b.y, tr.c.y)) > by1) continue;
                if (fmaxf(tr.a.z, fmaxf(tr.b.z, tr.c.z)) < bz0 || fminf(tr.a.z, fminf(tr.b.z, tr.c.z)) > bz1) continue;
                for (int k = 0; k < ns; k++) {
                    const Vector3 sp = ns > 1 ? capA + (capB - capA) * ((float)k / (float)(ns - 1)) : capA;
                    float tH; Vector3 nH;
                    if (_sweepSphereTri(sp, radius, dir, bestT, tr, tH, nH) && tH < bestT) { bestT = tH; bestN = nH; hitAny = true; }
                }
            }

            if (!hitAny) { total = total + disp; break; }

            // Stop one skin clear of the surface, measured ALONG ITS NORMAL: backing off one skin along the path leaves only skin * cos(angle)
            // when it is met at a slant, which is inside the depenetration threshold of the next step - the push-out then undid every
            // approach (a +-1.5 cm tremble against walls). Never negative, never beyond the move.
            const float approach = -Vector3::Dot(dir, bestN);
            float snapLen = bestT - SKIN_WIDTH / fmaxf(approach, kMinApproach);
            if (snapLen < 0.f) snapLen = 0.f;
            if (snapLen > len) snapLen = len;
            const Vector3 snap = dir * snapLen;
            total = total + snap; at = at + snap;
            timeLeft *= 1.f - snapLen / len;
            if (timeLeft < 1e-4f) break;

            const float slopeAngle = Vector3::Angle(Vector3::Up(), bestN);
            Vector3 pl = bestN;
            if (slopeAngle <= maxSlopeAngle) {
                if (gravityPass) break;                              // standing on a walkable slope
            } else if (!gravityPass) {
                // a wall: its plane is its horizontal normal (the part of an edge / corner normal that points up or down must not
                // lift or sink the body)
                const float nxz = sqrtf(bestN.x * bestN.x + bestN.z * bestN.z);
                if (nxz < 1e-4f) break;                              // a ceiling / floor seen from the side: nothing to slide along
                pl = Vector3(bestN.x / nxz, 0.f, bestN.z / nxz);
            }
            bool known = false;
            for (int i = 0; i < np; i++) if (Vector3::Dot(planes[i], pl) > 0.9995f) known = true;
            if (known || np >= MAX_PLANES) break;                    // the same surface again (contact tolerance): the move is done
            planes[np++] = pl;
            v = _clipToPlanes(vel, planes, np);
        }

        // never longer than the original move: nothing can amplify the velocity
        const float tm = total.Magnitude();
        if (tm > velMag) total = total * (velMag / tm);
        return total;
    }

private:
    static constexpr float kMinApproach = 0.2f;                           // a graze shallower than this backs off as if it were 0.2
    static float skinReach() { return SKIN_WIDTH / kMinApproach; }       // how far past the move the sweep looks: the largest back-off
    // The velocity closest to `v0` that moves into none of the planes (unit normals, n.v >= 0 for every one): v0 itself if it already
    // does; otherwise the best of "v0 slid along one plane", "v0 along the crease of two planes" and "no motion".
    static Vector3 _clipToPlanes(const Vector3& v0, const Vector3* n, int np) {
        const float eps = -1e-5f;
        auto feasible = [&](const Vector3& v) { for (int i = 0; i < np; i++) if (Vector3::Dot(v, n[i]) < eps) return false; return true; };
        if (feasible(v0)) return v0;
        Vector3 best = Vector3::Zero(); float bestD = v0.SqrMagnitude();
        for (int i = 0; i < np; i++) {
            const Vector3 v = v0 - n[i] * Vector3::Dot(v0, n[i]);
            const float d = (v0 - v).SqrMagnitude();
            if (d < bestD && feasible(v)) { bestD = d; best = v; }
        }
        for (int i = 0; i < np; i++) for (int j = i + 1; j < np; j++) {
            Vector3 c = Vector3::Cross(n[i], n[j]);
            const float cl = c.Magnitude();
            if (cl < 1e-4f) continue;
            c = c * (1.f / cl);
            const Vector3 v = c * Vector3::Dot(v0, c);
            const float d = (v0 - v).SqrMagnitude();
            if (d < bestD && feasible(v)) { bestD = d; best = v; }
        }
        return best;
    }
    static Vector3 _closestSegPt(const Vector3& a,const Vector3& b,const Vector3& p) {
        Vector3 ab=b-a; float l2=ab.SqrMagnitude();
        if (l2<1e-10f) return a;
        float t=Vector3::Dot(p-a,ab)/l2;
        if (t<0.f)t=0.f; else if (t>1.f)t=1.f;
        return a+ab*t;
    }
    static Vector3 _closestTriPt(const Vector3& p,const ColTri& tri) {
        Vector3 ab=tri.b-tri.a,ac=tri.c-tri.a,ap=p-tri.a;
        float d1=Vector3::Dot(ab,ap),d2=Vector3::Dot(ac,ap);
        if (d1<=0.f&&d2<=0.f) return tri.a;
        Vector3 bp=p-tri.b; float d3=Vector3::Dot(ab,bp),d4=Vector3::Dot(ac,bp);
        if (d3>=0.f&&d4<=d3) return tri.b;
        float vc=d1*d4-d3*d2;
        if (vc<=0.f&&d1>=0.f&&d3<=0.f) return tri.a+ab*(d1/(d1-d3));
        Vector3 cp=p-tri.c; float d5=Vector3::Dot(ab,cp),d6=Vector3::Dot(ac,cp);
        if (d6>=0.f&&d5<=d6) return tri.c;
        float vb=d5*d2-d1*d6;
        if (vb<=0.f&&d2>=0.f&&d6<=0.f) return tri.a+ac*(d2/(d2-d6));
        float va=d3*d6-d5*d4;
        if (va<=0.f&&(d4-d3)>=0.f&&(d5-d6)>=0.f) {
            float w=(d4-d3)/((d4-d3)+(d5-d6));
            return tri.b+(tri.c-tri.b)*w;
        }
        float denom=1.f/(va+vb+vc);
        return tri.a+ab*(vb*denom)+ac*(vc*denom);
    }
    static bool _capsuleTriPush(const Vector3& A,const Vector3& B,
                                 float r,const ColTri& tri,Vector3& pushOut)
    {
        Vector3 sp=(A+B)*0.5f,tp;
        for (int k=0;k<3;k++){tp=_closestTriPt(sp,tri);sp=_closestSegPt(A,B,tp);}
        tp=_closestTriPt(sp,tri);
        Vector3 diff=sp-tp; float d2=diff.SqrMagnitude();
        if (d2>=r*r) return false;
        float dist=sqrtf(d2),pen=r-dist;
        Vector3 dir;
        if (dist<1e-6f) {
            dir=Vector3::Cross(tri.b-tri.a,tri.c-tri.a).Normalised();
            if (Vector3::Dot(dir,sp-tri.a)<0.f) dir=-dir;
        } else dir=diff*(1.f/dist);
        pushOut=dir*pen; return true;
    }
    // is `p` (on the triangle's plane) inside the triangle? `n` = the triangle's unit normal
    static bool _pointInTri(const Vector3& p, const ColTri& t, const Vector3& n) {
        const float eps = -1e-5f;
        if (Vector3::Dot(Vector3::Cross(t.b - t.a, p - t.a), n) < eps) return false;
        if (Vector3::Dot(Vector3::Cross(t.c - t.b, p - t.b), n) < eps) return false;
        if (Vector3::Dot(Vector3::Cross(t.a - t.c, p - t.c), n) < eps) return false;
        return true;
    }

    // Exact swept sphere vs triangle: the first distance in [0, maxT] at which a sphere (centre p0, radius r) moving along the UNIT
    // vector `dir` touches the triangle - its face, one of its three edges (a cylinder of radius r) or one of its corners (a sphere of
    // radius r). outN = the contact normal (from the touched point toward the sphere centre).
    // The triangle is double sided: the face it counts is the one the sphere starts on. A sphere already inside the slab of its face and
    // moving into it is stopped at 0; one overlapping an edge or corner is left to the depenetration pass, and one moving away is never blocked.
    static bool _sweepSphereTri(const Vector3& p0, float r, const Vector3& dir, float maxT,
                                const ColTri& tri, float& outT, Vector3& outN)
    {
        Vector3 n = Vector3::Cross(tri.b - tri.a, tri.c - tri.a);
        const float nl = n.Magnitude();
        if (nl < 1e-10f) return false;
        n = n * (1.f / nl);
        const Vector3 winding = n;                               // the inside test needs the normal that matches the vertex order
        float s = Vector3::Dot(p0 - tri.a, n);
        if (s < 0.f) { n = n * -1.f; s = -s; }
        float bestT = maxT; bool found = false;

        // face
        const float dn = Vector3::Dot(dir, n);
        if (dn < -1e-6f) {
            const float t0 = (r - s) / dn;                      // distance until the sphere touches the plane (< 0: already within r of it)
            if (t0 <= bestT) {
                const float tc = t0 > 0.f ? t0 : 0.f;
                const Vector3 centre = p0 + dir * tc;
                const Vector3 contact = centre - n * (s + dn * tc);
                if (_pointInTri(contact, tri, winding)) { bestT = tc; outN = n; found = true; }
            }
        }

        // corners: |p0 + dir*t - v| = r
        const Vector3 vs[3] = { tri.a, tri.b, tri.c };
        for (int i = 0; i < 3; i++) {
            const Vector3 b = p0 - vs[i];
            const float bb = Vector3::Dot(b, b) - r * r;
            if (bb <= 0.f) continue;
            const float bd = Vector3::Dot(dir, b);
            if (bd >= 0.f) continue;
            const float disc = bd * bd - bb;
            if (disc < 0.f) continue;
            const float t = -bd - sqrtf(disc);
            if (t < 0.f || t >= bestT) continue;
            bestT = t; outN = (p0 + dir * t - vs[i]).Normalised(); found = true;
        }

        // edges: distance from the centre to the edge's line = r, with the touching point inside the edge
        const Vector3 es[3][2] = { {tri.a, tri.b}, {tri.b, tri.c}, {tri.c, tri.a} };
        for (int i = 0; i < 3; i++) {
            const Vector3 L = es[i][1] - es[i][0];
            const float LL = Vector3::Dot(L, L);
            if (LL < 1e-12f) continue;
            const Vector3 B = es[i][0] - p0;
            const float eDV = Vector3::Dot(L, dir), eBL = Vector3::Dot(B, L), dB = Vector3::Dot(dir, B);
            const float A = LL - eDV * eDV;                      // 0 when moving along the edge: its corners and the face cover that
            if (A < 1e-9f * LL) continue;
            const float C = LL * (Vector3::Dot(B, B) - r * r) - eBL * eBL;
            if (C <= 0.f) continue;                              // already within r of the edge's line
            const float Bq = 2.f * (eDV * eBL - LL * dB);
            const float disc = Bq * Bq - 4.f * A * C;
            if (disc < 0.f) continue;
            const float t = (-Bq - sqrtf(disc)) / (2.f * A);
            if (t < 0.f || t >= bestT) continue;
            const float f = (eDV * t - eBL) / LL;
            if (f < 0.f || f > 1.f) continue;
            bestT = t; outN = (p0 + dir * t - (es[i][0] + L * f)).Normalised(); found = true;
        }

        if (!found) return false;
        outT = bestT;
        return true;
    }
    static Vector3 _approxNormal(const Vector3& p,const Bounds& b) {
        Vector3 d=p-b.center;
        float ax=fabsf(d.x)-b.extents.x;
        float ay=fabsf(d.y)-b.extents.y;
        float az=fabsf(d.z)-b.extents.z;
        if (ax>=ay&&ax>=az) return {d.x>0.f?1.f:-1.f,0,0};
        if (ay>=ax&&ay>=az) return {0,d.y>0.f?1.f:-1.f,0};
        return {0,0,d.z>0.f?1.f:-1.f};
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// Global singletons
// ─────────────────────────────────────────────────────────────────────────────
inline CollisionWorld&         GetCollisionWorld()          { static CollisionWorld g;  return g; }
inline FixedUpdateAccumulator& GetFixedUpdateAccumulator()  { static FixedUpdateAccumulator g; return g; }
inline float                   GetInterpolationAlpha()      { return GetFixedUpdateAccumulator().Alpha(); }

// ─────────────────────────────────────────────────────────────────────────────
// Physics.*  — Unity-style free function shortcuts
// ─────────────────────────────────────────────────────────────────────────────
namespace Physics {
    static constexpr float gravity       = kDefaultGravity;          // m / s² (real gravity)
    static constexpr float fixedDeltaTime = FIXED_TIMESTEP; // 0.02 s

    inline bool Raycast(const Vector3& o,const Vector3& d,float dist,RaycastHit& h)
        { return GetCollisionWorld().Raycast(o,d,dist,h); }
    inline bool Raycast(const Vector3& o,const Vector3& d,float dist)
        { RaycastHit h; return GetCollisionWorld().Raycast(o,d,dist,h); }
    inline bool SphereCast(const Vector3& o,float r,const Vector3& d,float dist,RaycastHit& h)
        { return GetCollisionWorld().SphereCast(o,r,d,dist,h); }
    inline bool CapsuleCast(const Vector3& p0,const Vector3& p1,float r,
                             const Vector3& d,float dist,RaycastHit& h)
        { return GetCollisionWorld().CapsuleCast(p0,p1,r,d,dist,h); }
    inline bool BoxCast(const Vector3& o,const Vector3& half,
                        const Vector3& d,float dist,RaycastHit& h)
        { return GetCollisionWorld().BoxCast(o,half,d,dist,h); }
    inline bool LineCast(const Vector3& s,const Vector3& e,RaycastHit& h)
        { return GetCollisionWorld().LineCast(s,e,h); }
    inline bool CheckSphere (const Vector3& c,float r)
        { return GetCollisionWorld().CheckSphere(c,r); }
    inline bool CheckCapsule(const Vector3& p0,const Vector3& p1,float r)
        { return GetCollisionWorld().CheckCapsule(p0,p1,r); }
    inline bool CheckBox    (const Vector3& c,const Vector3& half)
        { return GetCollisionWorld().CheckBox(c,half); }
    inline int OverlapSphere (const Vector3& c,float r,Collider** res,int max)
        { return GetCollisionWorld().OverlapSphere(c,r,res,max); }
    inline int OverlapCapsule(const Vector3& p0,const Vector3& p1,float r,Collider** res,int max)
        { return GetCollisionWorld().OverlapCapsule(p0,p1,r,res,max); }
    inline int OverlapBox    (const Vector3& c,const Vector3& half,Collider** res,int max)
        { return GetCollisionWorld().OverlapBox(c,half,res,max); }
} // namespace Physics

} // namespace TDWorld
