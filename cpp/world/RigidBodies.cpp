// =============================================================================
// world/RigidBodies.cpp  -  Rigidbody-style simulation: AddForce / AddTorque / SetVelocity / mass / gravity / damping,
//                           bouncing and sliding against the world
// =============================================================================
// A Collision3D node is integrated here only while `simulated` is true (set by the first AddForce / AddTorque /
// SetVelocity / SetAngularVelocity) and not kinematic. Forces accumulate between steps and are applied in the next
// fixed step: v += F/m*dt, gravity, damping, then the move and the world response (bounciness / friction come from the
// collider's PhysicsMaterial). Characters are not simulated here: their velocity is what MoveAndSlide consumes.
// =============================================================================
#include "world/WorldInternal.h"

namespace TDWorld {

namespace {
float invMass(const Collision3D* c) { return c->mass > 1e-6f ? 1.f / c->mass : 0.f; }
float clampF(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
}

void rbAddForce(Collision3D* c, const Vector3& f, ForceMode mode) {
    if (!c) return;
    const float m = c->mass > 1e-6f ? c->mass : 1.f;
    if (Character3D* ch = as<Character3D>(c)) {        // a character: act on the velocity the engine moves it by
        const float dt = gScriptDt;
        switch (mode) {
        case ForceMode::Force:          ch->velocity += f * (dt / m); break;
        case ForceMode::Acceleration:   ch->velocity += f * dt;       break;
        case ForceMode::Impulse:        ch->velocity += f * (1.f / m); break;
        case ForceMode::VelocityChange: ch->velocity += f;            break;
        }
        return;
    }
    if (!c->kinematic) c->simulated = true;
    switch (mode) {
    case ForceMode::Force:          c->forceAcc += f;          break;          // newtons, applied over the next step
    case ForceMode::Acceleration:   c->forceAcc += f * m;      break;          // m/s^2, mass ignored
    case ForceMode::Impulse:        c->velocity   += f * (1.f / m); break;       // instant, depends on mass
    case ForceMode::VelocityChange: c->velocity   += f;          break;          // instant, mass ignored
    }
}

void rbAddTorque(Collision3D* c, const Vector3& t, ForceMode mode) {
    if (!c || c->is<Character3D>()) return;
    if (!c->kinematic) c->simulated = true;
    const float m = c->mass > 1e-6f ? c->mass : 1.f;
    switch (mode) {
    case ForceMode::Force:          c->torqueAcc += t;          break;
    case ForceMode::Acceleration:   c->torqueAcc += t * m;      break;
    case ForceMode::Impulse:        c->angVel    += t * (1.f / m); break;
    case ForceMode::VelocityChange: c->angVel    += t;          break;
    }
}

void rbSetVelocity(Collision3D* c, const Vector3& v) {
    if (!c) return;
    c->velocity = v;                                    // only the field: assigning Velocity never starts the rigid-body simulation (AddForce / AddTorque / SetAngularVelocity do),
                                                        // so a bullet with a collider stays a swept mover (moveByVelocity) and a character stays engine-driven
}
Vector3 rbGetVelocity(const Collision3D* c) { return c ? c->velocity : Vector3::Zero(); }
void rbSetAngularVelocity(Collision3D* c, const Vector3& v) {
    if (!c || c->is<Character3D>()) return;
    if (!c->kinematic) c->simulated = true;
    c->angVel = v;
}
void rbClearForces(Collision3D* c) { if (c) { c->forceAcc = Vector3::Zero(); c->torqueAcc = Vector3::Zero(); } }

// The sphere the world response treats the body as: radius + centre offset from the node's position.
static void proxyOf(const Collider& col, float& radius, Vector3& centre) {
    switch (col.shape) {
    case ColliderShape::Sphere:  radius = col.radius; centre = col.center; break;
    case ColliderShape::Capsule: {                       // the bottom sphere: it is what meets the ground
        radius = col.radius;
        float hh = col.height * 0.5f - col.radius; if (hh < 0.f) hh = 0.f;
        centre = col.center - (col.direction == 0 ? Vector3::Right() : col.direction == 2 ? Vector3::Back() : Vector3::Up()) * hh;
        break;
    }
    default: {
        Vector3 s = Vector3::Scale(col.size, col.worldScale);
        float m = s.x < s.y ? s.x : s.y; if (s.z < m) m = s.z;
        radius = m * 0.5f; centre = col.center; break;
    }
    }
}

void simulateRigidBodies(float dt) {
    for (int i = 0; i < gNodeCount; i++) {
        Node3D* n = gNodes[i];
        Collision3D* c = as<Collision3D>(n);
        if (!c) continue;
        if (!c->simulated || c->kinematic || n->inactive || c->is<Character3D>()) { c->forceAcc = c->torqueAcc = Vector3::Zero(); continue; }

        const float im = invMass(c);
        Vector3 v = c->velocity + c->forceAcc * (im * dt);
        if (c->useGravity) v.y += GRAVITY * dt;
        if (c->linearDamping > 0.f) v = v * (1.f / (1.f + c->linearDamping * dt));
        Vector3 w = c->angVel + c->torqueAcc * (im * dt);
        if (c->angularDamping > 0.f) w = w * (1.f / (1.f + c->angularDamping * dt));
        c->forceAcc = c->torqueAcc = Vector3::Zero();

        Vector3 pos = n->GetWorldPosition3D();
        Vector3 np = pos + v * dt;

        // world response (only a body that has a collider can touch anything)
        if (c->hasCollider && c->collider.enabled && !c->collider.isTrigger && c->collider.shape != ColliderShape::Mesh) {
            float r; Vector3 off; proxyOf(c->collider, r, off);
            float cx = np.x + off.x, cy = np.y + off.y, cz = np.z + off.z;
            const float ox = cx, oy = cy, oz = cz;
            Vector3 nrm = Vector3::Up();
            bool hit = resolveSphereMesh(cx, cy, cz, r, &nrm, 0.f);
            np.x += cx - ox; np.y += cy - oy; np.z += cz - oz;
            if (hit) {
                float l = nrm.Magnitude(); nrm = l > 1e-6f ? nrm * (1.f / l) : Vector3::Up();
                const float vn = Vector3::Dot(v, nrm);
                if (vn < 0.f) {
                    const float bounce = clampF(c->collider.material.bounciness, 0.f, 1.f);
                    const float mu = c->collider.material.dynamicFriction;
                    v = v - nrm * ((1.f + bounce) * vn);                         // remove the inward part, bounce back a fraction
                    Vector3 vt = v - nrm * Vector3::Dot(v, nrm);
                    float vtl = vt.Magnitude();
                    if (vtl > 1e-5f) {                                            // Coulomb friction on the sliding part
                        float dec = mu * (-vn) * (1.f + bounce);
                        float keep = vtl > dec ? (vtl - dec) / vtl : 0.f;
                        v = nrm * Vector3::Dot(v, nrm) + vt * keep;
                    }
                    if (bounce * (-vn) < 0.35f) v = v - nrm * Vector3::Dot(v, nrm);   // too small to bounce: come to rest on it
                }
                if (nrm.y > 0.7f && v.SqrMagnitude() < 0.0025f) v = Vector3::Zero();  // resting on a floor
            }
        }

        n->SetWorldPosition3D(np);
        const float DEG = 57.29578f;
        n->transform.rotation.x += w.x * DEG * dt;
        n->transform.rotation.y += w.y * DEG * dt;
        n->transform.rotation.z += w.z * DEG * dt;
        c->velocity = v; c->angVel = w;
        c->body.CommitState(Vector3(n->transform.position.x, n->transform.position.y, n->transform.position.z),
                            Vector3(n->transform.rotation.x, n->transform.rotation.y, n->transform.rotation.z));
    }
}

}  // namespace TDWorld

namespace TDWorld {
// Moves everything that has a Velocity and is not a simulated rigid body (those are integrated by simulateRigidBodies): a driven character
// slides along the world with gravity; a plain node (a bullet) just advances. Runs once per fixed step, before the physics step.
void moveByVelocity(float dt) {
    // The renderer draws a bodied node from its previous / current state snapshots, not from transform. The scripts' FixedUpdate committed the
    // state BEFORE this move, so every node moved here publishes its new pose too (prev = where it was, current = where it is now): without it the
    // per-frame check in ScriptComponent saw transform != state and SNAPPED the node to the sim position each frame, which judders at 36 fps
    // against the 50 Hz step (the whole picture seems to bob).
    auto publish = [](Node3D* nd) {
        if (Collision3D* cc = as<Collision3D>(nd)) cc->body.CommitState(nd->transform.position, nd->transform.rotation);
    };
    for (int ni = 0; ni < gNodeCount; ni++) {
        Node3D* n = gNodes[ni];
        if (!n || n->inactive) continue;
        if (Character3D* ch = as<Character3D>(n)) {
            if (ch->controller == CONTROLLER_NONE) continue;                // display characters (lobby) are not driven
            if (ch->manualMove) { ch->manualMove = false; continue; }       // the script moved it itself this step
            charMoveAndSlide(ch, ch->velocity);
            publish(ch);
            continue;
        }
        Collision3D* c = as<Collision3D>(n);
        if (c && (c->simulated || c->kinematic)) continue;
        if (n->velocity.x == 0.f && n->velocity.y == 0.f && n->velocity.z == 0.f) continue;
        const Vector3 from = n->GetWorldPosition3D();
        const Vector3 step = n->velocity * dt;
        if (c && c->hasCollider && c->collider.enabled) {
            // A moving node with a collider is swept, not teleported: it stops at the NEAREST thing on its path (a wall, a character, a collider
            // on a bone), and both nodes get OnCollisionEnter (OnTriggerEnter when a trigger is involved). It then stays there with zero velocity;
            // the script decides what happens next (a bullet retires itself, or sets Velocity again to fly on).
            c->projectile = true;
            Node3D* other = nullptr; Vector3 pt, nrm;
            const float r = c->collider.shape == ColliderShape::Sphere ? c->collider.radius : 0.f;
            if (projectileSweep(n, from, from + step, r, other, pt, nrm)) {
                const Vector3 v = n->velocity;
                n->transform.position.x += pt.x - from.x; n->transform.position.y += pt.y - from.y; n->transform.position.z += pt.z - from.z;
                n->velocity = Vector3::Zero();
                publish(n);
                dispatchSweepHit(n, other, pt, nrm, v);
                continue;
            }
        }
        n->transform.position.x += step.x; n->transform.position.y += step.y; n->transform.position.z += step.z;
        publish(n);
    }
}
}  // namespace TDWorld
