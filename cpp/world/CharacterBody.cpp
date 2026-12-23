// =============================================================================
// world/CharacterBody.cpp  -  Character3D movement API: MoveAndSlide, MoveAndCollide, Jump (+ the floor / wall / ceiling
//                             state the script reads back)
// =============================================================================
// MoveAndSlide(velocity): moves the capsule by velocity * dt, sliding along walls and floors (the engine's swept-capsule
// solver: capsuleCastMove). Afterwards IsOnFloor / IsOnWall / IsOnCeiling, GetFloorNormal, GetLastMotion, GetRealVelocity
// and GetSlideCollision(i) describe what happened, and GetVelocity() is what is left of the velocity after sliding.
// MoveAndCollide(motion): moves by `motion` and STOPS at the first contact (no sliding); returns that contact.
// Gravity is NOT added here: the script owns its velocity, so it decides what gravity means.
// =============================================================================
#include "world/WorldInternal.h"

namespace TDWorld {

// how far above a surface still counts as standing on it: the capsule rests one skin above the floor
static float groundTol() { return SKIN_WIDTH * 2.f + 0.01f; }
// how far the body is pulled down onto the ground after walking off a bump or down a slope. Small: a larger value glues the body to
// the ground over ledges and drops (it must fall off an edge like a real body, not be sucked down it)
static const float kGroundSnapMax = 0.10f;
static float stepDt() { return gScriptDt > 1e-5f ? gScriptDt : FIXED_TIMESTEP; }
static Vector3 feetOf(const Character3D* c) { return Vector3(c->transform.position.x, c->transform.position.y, c->transform.position.z); }

static void addSlide(Character3D* ch, Node3D* other, const Vector3& point, const Vector3& normal, const Vector3& relVel) {
    if (ch->slideCount >= Character3D::MAX_SLIDES) return;
    CollisionInfo& s = ch->slides[ch->slideCount++];
    s.other = other; s.point = point; s.normal = normal; s.relativeVelocity = relVel; s.impulse = 0.f;
}

// what is at `dir` from the capsule's middle within reach (so a slide can name the node it touched)
static Node3D* whatIsThere(Character3D* ch, const Vector3& feet, const Vector3& dir, float reach) {
    PhysicsHit h;
    Vector3 mid(feet.x, feet.y + ch->height * 0.5f, feet.z);
    if (physRaycast(mid, dir, reach, h, -1, ch)) return h.node;
    return nullptr;
}

bool charMoveAndSlide(Character3D* ch, const Vector3& v0) {
    if (!ch) return false;
    const float dt = stepDt(), r = ch->radius, h = ch->height;
    Vector3 v = v0;
    // Gravity is the ENGINE's, for every non-static body (like RigidBodies.cpp): it changes the node's own velocity.y and the move below updates
    // the position. A script only writes the horizontal part of node.Velocity; with useGravity off the script owns y too (flying, swimming).
    if (ch->useGravity) {
        float vy = ch->velocity.y;
        if (ch->pendingJump > 0.f) { vy = ch->pendingJump; ch->pendingJump = 0.f; }
        else if (ch->onFloor && vy <= 0.f) vy = 0.f;                               // standing on the floor: no pressing into it (a gravity step per tick made the body bob 14 mm up and down at 17 Hz)
        else { vy += GRAVITY * dt; if (vy < -TERMINAL_VELOCITY) vy = -TERMINAL_VELOCITY; }
        v.y = vy;
    } else if (ch->pendingJump > 0.f) { if (v.y < ch->pendingJump) v.y = ch->pendingJump; ch->pendingJump = 0.f; }

    const Vector3 start = feetOf(ch);
    Vector3 p = start;
    ch->slideCount = 0;
    bool wall = false, ceiling = false, floor = false;
    Vector3 wallN = Vector3::Zero();

    // 1) horizontal: slides along walls
    const Vector3 hd(v.x * dt, 0.f, v.z * dt);
    const float hl = hd.Magnitude();
    if (hl > 1e-7f) {
        Vector3 q = p;
        capsuleCastMove(q, hd, r, h, false, nullptr, &ch->collider);
        const Vector3 got(q.x - p.x, 0.f, q.z - p.z);
        if (got.Magnitude() < hl * 0.98f) {
            wall = true;
            Vector3 lost = hd - got; float ll = lost.Magnitude();
            wallN = ll > 1e-7f ? lost * (-1.f / ll) : hd * (-1.f / hl);
            Node3D* other = whatIsThere(ch, p, lost * (1.f / (ll > 1e-7f ? ll : 1.f)), r + 0.15f);
            addSlide(ch, other, Vector3(q.x, q.y + h * 0.5f, q.z) - wallN * r, wallN, v0);

            // STEP UP: a door sill / stair riser / kerb lower than stepOffset must not stop the capsule. Try: lift by the
            // step height (a ceiling may cut it short), move forward from there, drop back down; take it only when that
            // gets clearly further than the blocked move AND lands on walkable ground.
            float dbgRise = -1.f, dbgUp = -1.f, dbgFn = -1.f, dbgDy = -9.f; bool dbgLanded = false, dbgTried = false;
            if (ch->stepOffset > 0.02f && ch->onFloor && v.y < 1.0f) {
                dbgTried = true;
                Vector3 u = start;
                capsuleCastMove(u, Vector3(0.f, ch->stepOffset, 0.f), r, h, false, nullptr, &ch->collider);
                const float rise = u.y - start.y;
                dbgRise = rise;
                if (rise > 0.04f) {
                    Vector3 f = u;
                    capsuleCastMove(f, hd, r, h, false, nullptr, &ch->collider);
                    const float gotUp = Vector3(f.x - u.x, 0.f, f.z - u.z).Magnitude();
                    dbgUp = gotUp;
                    // A real step lets the lifted capsule move (nearly) the WHOLE way. A baseboard / trim strip in front of a
                    // wall gains only a few centimetres: accepting that "climbed" every wall and pulled the character
                    // onto it ("attracted to walls").
                    if (gotUp >= hl * 0.9f) {
                        Vector3 d = f; bool landed = false;
                        Vector3 fn2 = capsuleCastMove(d, Vector3(0.f, -(rise + groundTol() + 0.03f), 0.f), r, h, true, &landed, &ch->collider);
                        dbgLanded = landed; dbgFn = fn2.y; dbgDy = d.y - start.y;
                        // ... and the surface must carry the capsule's CENTRE, not just its rim (a narrow ledge does not)
                        bool centreSupported = false;
                        { PhysicsHit ch2;
                          centreSupported = physRaycast(Vector3(d.x, d.y + 0.3f, d.z), Vector3(0.f, -1.f, 0.f), 0.3f + groundTol() + 0.04f, ch2, -1, ch)
                                            && ch2.normal.y > 0.65f; }
                        if (landed && centreSupported && fn2.y > 0.65f && d.y > start.y + 0.01f) {
                            q = d;                                         // up and over
                            wall = gotUp < hl * 0.98f;
                            if (!wall) ch->slideCount = 0;
                        }
                    }
                }
            }

            // DIAGNOSTIC (rate limited, ~2 lines/s while pushing into something): what is in front of the capsule at which
            // height, and how the step-up attempt went. A doorway / sill that blocks shows up here.
            // only a REAL block is logged (under 85 % of the move got through): a graze along a trunk or the 1-3 % lost to a skin step is not
            if (wall && ch->IsLocalPlayer() && got.Magnitude() < hl * 0.85f) {
                static float sAcc = 0.f; sAcc += dt;
                if (sAcc >= 0.5f) {
                    sAcc = 0.f;
                    const Vector3 dirH = hd * (1.f / hl);
                    static const float hs[] = { 0.05f, 0.30f, 0.60f, 1.00f, 1.55f };
                    char buf[420]; int o = 0;
                    for (float hh : hs) {
                        PhysicsHit ph;
                        if (physRaycast(Vector3(start.x, start.y + hh, start.z), dirH, r + 0.45f, ph, -1, ch))
                            o += snprintf(buf + o, sizeof(buf) - o, " h%.2f:'%s' d=%.2f n=(%.2f,%.2f,%.2f)", hh, ph.node ? ph.node->name : "?", ph.distance, ph.normal.x, ph.normal.y, ph.normal.z);
                        else
                            o += snprintf(buf + o, sizeof(buf) - o, " h%.2f:-", hh);
                        if (o > (int)sizeof(buf) - 90) break;
                    }
                    LOGW("[Block] feet=(%.2f,%.2f,%.2f) dir=(%.2f,%.2f) moved=%.3f/%.3f step{tried=%d rise=%.2f up=%.3f landed=%d fnY=%.2f dY=%.2f} r=%.2f skin=%.3f |%s",
                         start.x, start.y, start.z, dirH.x, dirH.z, got.Magnitude(), hl, (int)dbgTried, dbgRise, dbgUp, (int)dbgLanded, dbgFn, dbgDy, r, SKIN_WIDTH, buf);
                }
            }
        }
        p = q;
    }

    // 2) vertical: lands on floors, stops under ceilings
    const float vd = v.y * dt, yBefore = p.y;
    bool grounded = false;
    Vector3 fn = capsuleCastMove(p, Vector3(0.f, vd, 0.f), r, h, true, &grounded, &ch->collider);
    if (vd <= 0.f) floor = grounded || groundProbe(ch, groundTol(), 0.f) <= groundTol();
    if (vd <= 0.f && !floor && ch->onFloor && ch->useGravity) {
        // Walked off a bump or down a slope: stay on the ground for up to a step's height instead of flying for a tick (the replacement for the old press-down)
        Vector3 q = p; bool landed = false;
        Vector3 fn2 = capsuleCastMove(q, Vector3(0.f, -kGroundSnapMax, 0.f), r, h, true, &landed, &ch->collider);
        if (landed) { p = q; fn = fn2; floor = true; }
    }
    else {
        if ((p.y - yBefore) < vd * 0.5f || headClearance(ch, 0.02f) < 0.015f) ceiling = true;
        if (!ceiling && groundProbe(ch, groundTol(), 0.f) <= 0.f) floor = true;
    }
    if (floor) {
        ch->floorNormal = fn.Magnitude() > 0.5f ? fn * (1.f / fn.Magnitude()) : Vector3::Up();
        addSlide(ch, nullptr, Vector3(p.x, p.y, p.z), ch->floorNormal, v0);
    }
    if (ceiling) addSlide(ch, nullptr, Vector3(p.x, p.y + h, p.z), Vector3(0.f, -1.f, 0.f), v0);

    ch->transform.position.x = p.x; ch->transform.position.y = p.y; ch->transform.position.z = p.z;
    ch->onFloor = floor; ch->onWall = wall; ch->onCeiling = ceiling;
    if (!floor) ch->floorNormal = Vector3::Up();
    ch->body.isGrounded = floor;
    ch->lastMotion = p - start;
    ch->realVelocity = ch->lastMotion * (1.f / dt);

    // what is left of the velocity: the part that pushed into a surface is gone
    if (wall) { float d = Vector3::Dot(v, wallN); if (d < 0.f) v = v - wallN * d; }
    if (floor && v.y < 0.f) v.y = 0.f;
    if (ceiling && v.y > 0.f) v.y = 0.f;
    ch->velocity = v;
    return wall || floor || ceiling;
}

CollisionInfo* charMoveAndCollide(Character3D* ch, const Vector3& motion) {
    if (!ch) return nullptr;
    const float dt = stepDt(), r = ch->radius, h = ch->height;
    const Vector3 start = feetOf(ch);
    const float ml = motion.Magnitude();
    ch->slideCount = 0;
    if (ml < 1e-7f) { ch->lastMotion = Vector3::Zero(); ch->realVelocity = Vector3::Zero(); return nullptr; }
    const Vector3 dir = motion * (1.f / ml);

    Vector3 q = start;
    bool grounded = false;
    Vector3 fn = capsuleCastMove(q, motion, r, h, motion.y < 0.f, &grounded, &ch->collider);
    const Vector3 got = q - start;
    const float along = Vector3::Dot(got, dir);
    CollisionInfo* hit = nullptr;
    Vector3 end = q;
    if (along < ml * 0.98f) {                                   // something was in the way: stop where it started to block
        end = start + dir * (along > 0.f ? along : 0.f);
        Vector3 n = (grounded && fn.Magnitude() > 0.5f && motion.y < 0.f) ? fn * (1.f / fn.Magnitude()) : dir * -1.f;
        Node3D* other = whatIsThere(ch, end, dir, r + 0.15f);
        addSlide(ch, other, Vector3(end.x, end.y + h * 0.5f, end.z) + dir * r, n, motion * (1.f / dt));
        hit = &ch->slides[0];
    }
    ch->transform.position.x = end.x; ch->transform.position.y = end.y; ch->transform.position.z = end.z;
    ch->onFloor = grounded || groundProbe(ch, groundTol(), 0.f) <= groundTol();
    ch->body.isGrounded = ch->onFloor;
    if (ch->onFloor) ch->floorNormal = (grounded && fn.Magnitude() > 0.5f) ? fn * (1.f / fn.Magnitude()) : Vector3::Up();
    ch->lastMotion = end - start;
    ch->realVelocity = ch->lastMotion * (1.f / dt);
    return hit;
}

// Puts the character somewhere else NOW (a respawn): the engine's own way to place a body, so velocity, floor state and render interpolation
// start clean at the new spot. Scripts do not write transform.Position of a character during play.
void charTeleport(Character3D* ch, const Vector3& pos) {
    if (!ch) return;
    ch->transform.position.x = pos.x; ch->transform.position.y = pos.y; ch->transform.position.z = pos.z;
    ch->pendingJump = 0.f; ch->velocity = Vector3::Zero(); ch->realVelocity = Vector3::Zero(); ch->lastMotion = Vector3::Zero();
    ch->onFloor = false; ch->onWall = false; ch->onCeiling = false;
    ch->lastWorldPosValid = false;
    ch->body.InitState(ch->transform.position, ch->transform.rotation);
}

bool charJump(Character3D* ch, float force) {
    if (!ch || !ch->onFloor) return false;
    ch->pendingJump = force;           // the next MoveAndSlide moves up at least this fast
    ch->velocity.y = force;
    ch->onFloor = false;
    return true;
}

}  // namespace TDWorld
