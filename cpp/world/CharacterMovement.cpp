// =============================================================================
// world/CharacterMovement.cpp  -  Character controller helpers: swept capsule move, ground probe, head clearance, unstick
// (split out of the old world/*.cpp; shared state: WorldInternal.h, public API: World.h)
// =============================================================================
#include "world/WorldInternal.h"

namespace TDWorld {

// =============================================================================
// resolveRegisteredColliders — the character capsule against registered Box / Sphere / Capsule colliders, each as ITS
// OWN shape (a CapsuleCollider3D is a capsule, a SphereCollider3D a sphere, a BoxCollider3D a box).
// The capsule is the segment A-B (centres of its end spheres) swept by `radius`. A contact exists when the segment is
// closer than radius + skin/2 to the shape (same half-skin threshold as the triangle solver, so resting is stable).
// =============================================================================
}  // namespace TDWorld

// Declared in WorldInternal.h inside namespace WorldInternal, so it must be DEFINED there (it was in TDWorld: link error).
namespace WorldInternal {
// May `mover` (null = anything) interact with the MeshCollider3D that triangle `tri` of the world cache belongs to? (layers)
static bool meshTriAllowed(int tri, const Collider* mover) {
    if (!mover) return true;
    const Node3D* mn = gColNodeAABBs[gTriChunk[tri]].node;
    const Collision3D* cn = mn ? as<Collision3D>(const_cast<Node3D*>(mn)) : nullptr;
    return !cn || collidersInteract(mover, &cn->collider);
}

// Appends the capsule's contacts with every registered Box / Sphere / Capsule collider it may touch (layers) to out[n..]: the unit normal out
// of the collider and the penetration, each collider as its own shape. Returns the new count.
static int gatherRegisteredContacts(const TDWorld::Vector3& pos, float radius, float height, const Collider* mover, Contact* out, int n, int maxOut)
{
    CollisionWorld& cw = GetCollisionWorld();
    const float R = radius + SKIN_WIDTH * 0.5f;
    const Vector3 A(pos.x, pos.y + radius, pos.z);
    const Vector3 B(pos.x, pos.y + height - radius, pos.z);
    for (int ci = 0; ci < cw.count; ci++) {
        Collider* c = cw.colliders[ci];
        if (!c || !c->enabled || c->isTrigger || c->shape == ColliderShape::Mesh || c == mover || !collidersInteract(mover, c)) continue;
        Vector3 push = Vector3::Zero(); float pen = 0.f;

        if (c->shape == ColliderShape::Box) {
            // Exact distance between the capsule's axis (a vertical segment) and the box: the axes separate, so it is the
            // horizontal distance to the box's footprint combined with the vertical gap between the two height ranges.
            const Bounds box = c->GetBounds();
            const float mnx = box.center.x - box.extents.x, mxx = box.center.x + box.extents.x;
            const float mny = box.center.y - box.extents.y, mxy = box.center.y + box.extents.y;
            const float mnz = box.center.z - box.extents.z, mxz = box.center.z + box.extents.z;
            const float ex = fmaxf(fmaxf(mnx - pos.x, 0.f), pos.x - mxx);          // horizontal gap to the footprint (0 = axis inside it)
            const float ez = fmaxf(fmaxf(mnz - pos.z, 0.f), pos.z - mxz);
            const float ey = fmaxf(fmaxf(mny - B.y, 0.f), A.y - mxy);              // vertical gap between the axis and the box
            const float d2 = ex * ex + ey * ey + ez * ez;
            if (d2 >= R * R) continue;
            if (d2 > 1e-10f) {                                                    // outside the box: out along the closest-point direction
                const float dist = sqrtf(d2);
                push = Vector3(ex > 0.f ? (pos.x < mnx ? -ex : ex) : 0.f, ey > 0.f ? (A.y > mxy ? ey : -ey) : 0.f, ez > 0.f ? (pos.z < mnz ? -ez : ez) : 0.f) * (1.f / dist);
                pen = R - dist;
            } else {                                                              // the axis is inside the box: leave through the nearest face
                const float dxm = pos.x - mnx, dxp = mxx - pos.x, dzm = pos.z - mnz, dzp = mxz - pos.z;
                const float up = mxy - A.y, dn = B.y - mny;                      // lift out over the top / push down out of the underside
                float best = dxm; push = Vector3(-1.f, 0.f, 0.f);
                if (dxp < best) { best = dxp; push = Vector3( 1.f, 0.f, 0.f); }
                if (dzm < best) { best = dzm; push = Vector3(0.f, 0.f, -1.f); }
                if (dzp < best) { best = dzp; push = Vector3(0.f, 0.f,  1.f); }
                if (up  < best) { best = up;  push = Vector3(0.f,  1.f, 0.f); }
                if (dn  < best) { best = dn;  push = Vector3(0.f, -1.f, 0.f); }
                pen = best + R;
            }
        }
        else if (c->shape == ColliderShape::Sphere) {
            const Vector3 ctr = c->worldPos + c->center;
            const Vector3 ab = B - A; const float l2 = ab.SqrMagnitude();
            float t = l2 > 1e-10f ? Vector3::Dot(ctr - A, ab) / l2 : 0.f; t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
            const Vector3 q = A + ab * t;
            const Vector3 d = q - ctr; const float dist = d.Magnitude();
            const float rr = R + c->radius;
            if (dist >= rr) continue;
            push = dist > 1e-6f ? d * (1.f / dist) : Vector3::Up();
            pen = rr - dist;
        }
        else {   // Capsule: segment vs segment
            Vector3 p0, p1; c->GetCapsulePoints(p0, p1);
            float s = 0.f, t = 0.f;
            const float d2 = SegmentSegmentDistSq(A, B, p0, p1, s, t);
            const float rr = R + c->radius;
            if (d2 >= rr * rr) continue;
            const Vector3 q1 = A + (B - A) * s, q2 = p0 + (p1 - p0) * t;
            const Vector3 d = q1 - q2; const float dist = sqrtf(d2);
            if (dist > 1e-6f) push = d * (1.f / dist);
            else { Vector3 h(pos.x - (p0.x + p1.x) * 0.5f, 0.f, pos.z - (p0.z + p1.z) * 0.5f); const float hl = h.Magnitude(); push = hl > 1e-6f ? h * (1.f / hl) : Vector3(1.f, 0.f, 0.f); }
            pen = rr - dist;
        }
        if (pen <= 0.0005f) continue;
        PushAddContact(out, n, maxOut, push, pen);
    }
    return n;
}

// THE penetration resolver: every contact of the pose - registered colliders AND mesh triangles (`tris`, may be null) - is gathered first and
// answered by ONE displacement (SolvePushOut), so a character in front of a sharp or asymmetric corner is moved once, along the dominant
// surface, instead of being pushed by each surface in turn (which is what made it jitter). At most collisionSteps passes for a deep overlap.
// Returns true if anything was touched; *outNormal = the first pass's dominant contact normal (floor-like when y > 0.65).
static bool resolveContacts(TDWorld::Vector3& pos, float radius, float height, const ColTri* tris, int triCount,
                            TDWorld::Vector3* outNormal, const Collider* mover)
{
    if (outNormal) *outNormal = Vector3::Zero();
    static Contact cs[MAX_CONTACTS_WLD];
    bool any = false;
    const int limit = gSettings.physics.collisionSteps;       // every pass is one resolution step; at the limit the rest of a deep overlap waits for the next call
    for (int pass = 0; pass < limit; pass++) {
        int n = gatherRegisteredContacts(pos, radius, height, mover, cs, 0, MAX_CONTACTS_WLD);
        if (tris && triCount > 0) n = GetCollisionWorld().GatherMeshContacts(pos, radius, height, tris, triCount, 0.5f, cs, n, MAX_CONTACTS_WLD);
        if (n == 0) break;
        Vector3 dominant;
        const Vector3 d = SolvePushOut(cs, n, radius, &dominant);
        if (!any && outNormal) *outNormal = dominant;
        any = true;
        pos = pos + d;
        if (d.SqrMagnitude() < 1e-10f) break;
    }
    return any;
}

bool resolveRegisteredColliders(TDWorld::Vector3& pos, float radius, float height, TDWorld::Vector3* outNormal, const TDWorld::Collider* mover)
{
    return resolveContacts(pos, radius, height, nullptr, 0, outNormal, mover);
}
}  // namespace WorldInternal

namespace TDWorld {

// Moves `pos` by `move` and pushes it out of everything it overlaps (registered colliders and the mesh triangles `tris`, one unified correction
// per pose - see resolveContacts), in sub-steps of at most half a radius so a fast move can not jump over a thin collider (they are
// depenetrated, not swept). Any push is carried into the next sub-step.
// Returns true if anything was touched; *outNormal = the floor-like contact if there was one, else the first contact's normal.
static bool moveThroughRegistered(Vector3& pos, const Vector3& move, float radius, float height, Vector3* outNormal, const Collider* mover,
                                  const ColTri* tris = nullptr, int triCount = 0)
{
    if (outNormal) *outNormal = Vector3::Zero();
    const bool registered = GetCollisionWorld().count > 0;
    if (!registered && triCount == 0) { pos = pos + move; return false; }
    int n = 1;
    if (registered) {
        const float step = fmaxf(radius * 0.5f, 0.05f);
        n = (int)ceilf(move.Magnitude() / step); if (n < 1) n = 1; if (n > 16) n = 16;
    }
    const Vector3 base = pos;
    Vector3 carry = Vector3::Zero();
    bool any = false; float bestY = 0.f;
    for (int i = 1; i <= n; i++) {
        const Vector3 along = base + move * ((float)i / (float)n);
        pos = along + carry;
        Vector3 nrm = Vector3::Zero();
        if (resolveContacts(pos, radius, height, tris, triCount, &nrm, mover)) {
            if (outNormal && (!any || nrm.y > bestY)) { bestY = nrm.y; *outNormal = nrm; }
            any = true;
            carry = pos - along;
        }
    }
    return any;
}

// The mesh triangles a capsule at `pos` moving by `move` can reach: the capsule's bounds swept along the move (NOT grown all round by the
// move's length - nothing behind the body matters) plus the far end of the skin back-off. Straight from the spatial grid, filtered by layer.
// Returns how many were written to out (at most MAX_NEAR_TRIS).
static int gatherNearTris(const TDWorld::Vector3& pos, const TDWorld::Vector3& move, float radius, float height, const Collider* mover, TDWorld::ColTri* out)
{
    static int idx[MAX_NEAR_TRIS];
    const float g = radius + SKIN_WIDTH * 5.f;
    const int n = worldTrisInBox(pos.x - g + fminf(move.x, 0.f), pos.y - SKIN_WIDTH * 5.f + fminf(move.y, 0.f), pos.z - g + fminf(move.z, 0.f),
                                 pos.x + g + fmaxf(move.x, 0.f), pos.y + height + SKIN_WIDTH * 5.f + fmaxf(move.y, 0.f), pos.z + g + fmaxf(move.z, 0.f),
                                 idx, MAX_NEAR_TRIS);
    int count = 0;
    for (int k = 0; k < n; k++) if (meshTriAllowed(idx[k], mover)) out[count++] = gCachedWorldTris[idx[k]];
    return count;
}

// The script-facing push-out (Character3D.PushOut): the SAME unified resolver the move ends with, so the two can never disagree about where the
// body should rest (a separate sphere-based push-out with its own radius used to fight the sweep's skin).
bool charDepenetrate(Character3D* ch)
{
    if (!ch) return false;
    const float r = ch->radius, h = ch->height;
    TDWorld::Vector3 pos(ch->transform.position.x, ch->transform.position.y, ch->transform.position.z);
    static TDWorld::ColTri nearby[MAX_NEAR_TRIS];
    const int n = gatherNearTris(pos, TDWorld::Vector3::Zero(), r, h, &ch->collider, nearby);
    const bool hit = resolveContacts(pos, r, h, nearby, n, nullptr, &ch->collider);
    ch->transform.position.x = pos.x; ch->transform.position.y = pos.y; ch->transform.position.z = pos.z;
    return hit;
}

// =============================================================================
// capsuleCastMove  —  Unity CharacterController-style swept move.
// pos      : capsule feet position (modified in place)
// vel      : intended displacement this step (NOT per-second, per-step)
// radius   : capsule radius
// height   : capsule total height
// isGravity: true for the downward gravity pass (steeper slopes stop movement)
// Returns the floor contact normal if grounded, else Zero.
// =============================================================================
TDWorld::Vector3 capsuleCastMove(TDWorld::Vector3& pos,
                                  const TDWorld::Vector3& vel,
                                  float radius, float height,
                                  bool isGravity,
                                  bool* outGrounded,
                                  const Collider* mover)
{
    if (outGrounded) *outGrounded = false;
    if (vel.SqrMagnitude() < 1e-14f) return TDWorld::Vector3::Zero();

    TDWorld::Vector3 floorN = TDWorld::Vector3::Zero();

    // Collect nearby tris: only those inside the capsule's swept bounds
    static TDWorld::ColTri nearby[MAX_NEAR_TRIS];
    const int nearCount = gatherNearTris(pos, vel, radius, height, mover, nearby);

    if (nearCount == 0) {
        Vector3 cn = Vector3::Zero();
        if (moveThroughRegistered(pos, vel, radius, height, &cn, mover) && cn.y > 0.65f) {
            floorN = cn; if (outGrounded) *outGrounded = true;
        }
        return floorN;
    }

    // Swept move via CollideAndSlide
    TDWorld::Vector3 result = GetCollisionWorld().CollideAndSlide(
        pos, vel, radius, height,
        nearby, nearCount,
        isGravity, 0, gSettings.physics.collisionSteps, !isGravity, 46.f);

    // ── Teleport guard ────────────────────────────────────────────────────────
    // If CollideAndSlide returns a displacement larger than the original velocity
    // magnitude (can happen when sweep T is NaN or geometry is degenerate),
    // clamp it to the original vel magnitude so the player never moves more than
    // one step's worth of distance in a single call.
    float velMag    = vel.Magnitude();
    float resultMag = result.Magnitude();
    if (resultMag > velMag + SKIN_WIDTH)
        result = result * ((velMag + SKIN_WIDTH) / resultMag);

    // Depenetrate (only closer than half the skin: the sweep rests at one skin, so resting contact never fights it). Everything the
    // capsule overlaps - registered colliders and mesh triangles - is answered by ONE correction per pose, walked in sub-steps along the
    // move (a thin box can not be tunnelled).
    Vector3 cn = Vector3::Zero();
    const bool hitCol = moveThroughRegistered(pos, result, radius, height, &cn, mover, nearby, nearCount);
    if (hitCol && cn.y > 0.65f) { floorN = cn; if (outGrounded) *outGrounded = true; }

    // Floor detection on a COPY of the position with a wider reach (2 skins), so a character resting one skin above
    // the floor is still "grounded" every step instead of flickering between grounded and falling.
    if (!(outGrounded && *outGrounded)) {
        TDWorld::Vector3 probe = pos, pn = TDWorld::Vector3::Zero();
        const bool near = GetCollisionWorld().ResolveCapsuleVsMesh(probe, radius, height, nearby, nearCount, &pn, 55.f, 2.0f);
        if (near && pn.y > 0.65f) { floorN = pn; if (outGrounded) *outGrounded = true; }
    }

    return floorN;
}

// Vertical ray (dirY = -1 down, +1 up) vs one triangle (Moller-Trumbore, double sided).
// tHit = distance along the ray, ny = the triangle's unit normal Y.
static bool rayTriVertical(float ox, float oy, float oz, float dirY,
                           const TDWorld::ColTri& tr, float& tHit, float& ny)
{
    const float e1x = tr.b.x - tr.a.x, e1y = tr.b.y - tr.a.y, e1z = tr.b.z - tr.a.z;
    const float e2x = tr.c.x - tr.a.x, e2y = tr.c.y - tr.a.y, e2z = tr.c.z - tr.a.z;
    // normal = e1 x e2
    float nx_ = e1y * e2z - e1z * e2y;
    float ny_ = e1z * e2x - e1x * e2z;
    float nz_ = e1x * e2y - e1y * e2x;
    const float nl = sqrtf(nx_ * nx_ + ny_ * ny_ + nz_ * nz_);
    if (nl < 1e-9f) return false;
    ny = ny_ / nl;
    // D = (0, dirY, 0):  pvec = D x e2
    const float px = dirY * e2z, py = 0.f, pz = -dirY * e2x;
    const float det = e1x * px + e1y * py + e1z * pz;
    if (fabsf(det) < 1e-9f) return false;
    const float inv = 1.f / det;
    const float tx = ox - tr.a.x, ty = oy - tr.a.y, tz = oz - tr.a.z;
    const float u = (tx * px + ty * py + tz * pz) * inv;
    if (u < 0.f || u > 1.f) return false;
    // qvec = tvec x e1
    const float qx = ty * e1z - tz * e1y;
    const float qy = tz * e1x - tx * e1z;
    const float qz = tx * e1y - ty * e1x;
    const float v = (dirY * qy) * inv;
    if (v < 0.f || u + v > 1.f) return false;
    const float t = (e2x * qx + e2y * qy + e2z * qz) * inv;
    if (t < 0.f) return false;
    tHit = t;
    return true;
}

// =============================================================================
// groundProbe — see world/World.h. Distance from feet down to the nearest support.
// =============================================================================
float groundProbe(Node3D* node, float maxDist, float stepUp)
{
    if (!node) return 1e9f;
    const float r = charRadius(node), h = charHeight(node);
    const float fx = node->transform.position.x, fy = node->transform.position.y, fz = node->transform.position.z;
    float best = 1e9f;
    auto consider = [&](float gap) {
        if (gap > maxDist || gap < -stepUp) return;
        if (gap < best) best = gap;          // smallest gap = highest support under the feet
    };

    // registered colliders — treated as AABBs, exactly like resolveCollisions() Phase 2,
    //     so "what pushes me out" and "what I can stand on" always agree.
    {
        CollisionWorld& cw = GetCollisionWorld();
        Collider* self = &must<Collision3D>(node).collider;
        for (int ci = 0; ci < cw.count; ci++) {
            Collider* c = cw.colliders[ci];
            if (!c || !c->enabled || c->isTrigger || c == self || !collidersInteract(self, c)) continue;
            Bounds b = c->GetBounds();
            const float mnx = b.center.x - b.extents.x, mxx = b.center.x + b.extents.x;
            const float mnz = b.center.z - b.extents.z, mxz = b.center.z + b.extents.z;
            const float top = b.center.y + b.extents.y;
            const float dx = fmaxf(fmaxf(mnx - fx, 0.f), fx - mxx);
            const float dz = fmaxf(fmaxf(mnz - fz, 0.f), fz - mxz);
            const float gapTop = fy - top;
            // The feet circle must overlap the top face. A surface ABOVE the feet (a step) gets a
            // few cm of look-ahead: collision leaves the character resting r + skin away from the
            // step's side face, so without it a curb you are pressed against is never "seen" and
            // can't be climbed.
            const float reach = (gapTop < 0.f) ? (r + 0.04f) : r;
            if (dx * dx + dz * dz > reach * reach) continue;
            consider(gapTop);
        }
    }

    // cached mesh triangles — a FAN OF VERTICAL RAYS, not a capsule sweep.
    //     The previous sweep started stepUp above the feet and counted ANY hit as ground,
    //     including a wall or ceiling the capsule was merely touching at its start pose
    //     (hit at t = 0). Beside a house corner that read as "a 0.35 m step up" and popped
    //     the player upward; under an overhang it pushed the player INTO the ceiling.
    //     Rays only report surfaces whose normal is floor-like (|n.y| > 0.65), so walls
    //     and steep faces can never be mistaken for support.
    if (gColNodeCount > 0) {
        static TDWorld::ColTri nearby[MAX_NEAR_TRIS];
        int nearCount = 0;
        const float R = r + SKIN_WIDTH;
        {
            static int idx[MAX_NEAR_TRIS];
            const int n = worldTrisInBox(fx - R, fy - maxDist, fz - R, fx + R, fy + stepUp, fz + R, idx, MAX_NEAR_TRIS);
            const Collider* me = &must<Collision3D>(node).collider;
            for (int k = 0; k < n; k++) if (meshTriAllowed(idx[k], me)) nearby[nearCount++] = gCachedWorldTris[idx[k]];
        }
        if (nearCount > 0) {
            const float k = r * 0.8f;
            const float sx[5] = { 0.f,  k, -k, 0.f, 0.f };
            const float sz[5] = { 0.f, 0.f, 0.f,  k, -k };
            const float oy = fy + stepUp;
            for (int si = 0; si < 5; si++) {
                const float ox = fx + sx[si], oz = fz + sz[si];
                float bestT = 1e9f;
                for (int t = 0; t < nearCount; t++) {
                    const TDWorld::ColTri& tr = nearby[t];
                    // quick reject on XZ bounds
                    if (ox < fminf(tr.a.x, fminf(tr.b.x, tr.c.x)) || ox > fmaxf(tr.a.x, fmaxf(tr.b.x, tr.c.x))) continue;
                    if (oz < fminf(tr.a.z, fminf(tr.b.z, tr.c.z)) || oz > fmaxf(tr.a.z, fmaxf(tr.b.z, tr.c.z))) continue;
                    float tHit, ny;
                    if (!rayTriVertical(ox, oy, oz, -1.f, tr, tHit, ny)) continue;
                    if (fabsf(ny) <= 0.65f) continue;          // wall / steep: not support
                    if (tHit < bestT) bestT = tHit;
                }
                if (bestT < 1e8f) consider(bestT - stepUp);    // gap = feet - surface
            }
        }
    }
    return best;
}

// =============================================================================
// headClearance — free space above the top of the capsule, up to maxDist.
// Boxes: the underside of any collider whose footprint overlaps the head circle.
// Mesh: upward vertical rays against ANY triangle that is not a wall (|n.y| > 0.3,
// so flat ceilings and slanted undersides both count). Returns maxDist if clear.
// =============================================================================
float headClearance(Node3D* node, float maxDist)
{
    if (!node) return maxDist;
    const float r = charRadius(node), h = charHeight(node);
    const float fx = node->transform.position.x, fy = node->transform.position.y, fz = node->transform.position.z;
    const float headY = fy + h;
    float best = maxDist;

    {
        CollisionWorld& cw = GetCollisionWorld();
        Collider* self = &must<Collision3D>(node).collider;
        for (int ci = 0; ci < cw.count; ci++) {
            Collider* c = cw.colliders[ci];
            if (!c || !c->enabled || c->isTrigger || c == self || !collidersInteract(self, c)) continue;
            Bounds b = c->GetBounds();
            const float dx = fmaxf(fmaxf((b.center.x - b.extents.x) - fx, 0.f), fx - (b.center.x + b.extents.x));
            const float dz = fmaxf(fmaxf((b.center.z - b.extents.z) - fz, 0.f), fz - (b.center.z + b.extents.z));
            if (dx * dx + dz * dz > r * r) continue;
            const float bottom = b.center.y - b.extents.y;
            const float gap = bottom - headY;
            if (gap >= -0.05f && gap < best) best = gap < 0.f ? 0.f : gap;
        }
    }
    if (gColNodeCount > 0) {
        const float R = r + SKIN_WIDTH;
        const float k = r * 0.8f;
        const float sx[5] = { 0.f,  k, -k, 0.f, 0.f };
        const float sz[5] = { 0.f, 0.f, 0.f,  k, -k };
        static int idx[MAX_NEAR_TRIS];
        const int n = worldTrisInBox(fx - R, headY - 0.05f, fz - R, fx + R, headY + maxDist, fz + R, idx, MAX_NEAR_TRIS);
        for (int si = 0; si < 5; si++) {
            const float ox = fx + sx[si], oz = fz + sz[si], oy = headY - 0.05f;
            for (int k = 0; k < n; k++) {
                if (!meshTriAllowed(idx[k], &must<Collision3D>(node).collider)) continue;
                const TDWorld::ColTri& tr = gCachedWorldTris[idx[k]];
                float tHit, ny;
                if (!rayTriVertical(ox, oy, oz, 1.f, tr, tHit, ny)) { continue; }
                if (fabsf(ny) <= 0.3f) continue;
                const float gap = tHit - 0.05f;
                if (gap < best) best = gap < 0.f ? 0.f : gap;
            }
        }
    }
    return best;
}

// Does a capsule with its feet at (fx,fy,fz) overlap solid geometry? (Non-destructive:
// resolveSphereMesh works on a scratch copy.) Radius is shrunk 5% so plain contact
// — which PushOut deliberately leaves behind — does not count as an overlap.
bool capsuleOverlapsAt(Node3D* node, float fx, float fy, float fz)
{
    const float r = charRadius(node) * 0.95f, h = charHeight(node);
    float x = fx, y = fy + r, z = fz;
    TDWorld::Vector3 n;
    return resolveSphereMesh(x, y, z, r, &n, h);
}

// Finds the nearest free pose within maxDist (rings outward, preferring sideways/up
// over down) and moves the node there. Returns true if the node was moved.
bool unstickNode(Node3D* node, float maxDist)
{
    if (!node) return false;
    const float ox = node->transform.position.x, oy = node->transform.position.y, oz = node->transform.position.z;
    if (!capsuleOverlapsAt(node, ox, oy, oz)) return false;      // nothing to fix
    static const float rings[] = { 0.f, 0.15f, 0.3f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.5f, 6.5f, 9.0f };
    static const float lifts[] = { 0.f, 0.15f, 0.35f, 0.7f, 1.2f, -0.15f };
    for (int ri = 0; ri < 12; ri++) {
        if (rings[ri] > maxDist) break;
        const int dirs = (ri == 0) ? 1 : 8;
        for (int li = 0; li < 6; li++) {
            for (int d = 0; d < dirs; d++) {
                const float ang = d * (6.2831853f / 8.f);
                const float cx = ox + cosf(ang) * rings[ri];
                const float cz = oz + sinf(ang) * rings[ri];
                float cy = oy + lifts[li];
                if (capsuleOverlapsAt(node, cx, cy, cz)) continue;
                node->transform.position.x = cx; node->transform.position.y = cy; node->transform.position.z = cz;
                return true;
            }
        }
    }
    return false;
}
}  // namespace TDWorld

