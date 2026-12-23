#pragma once
// nodes/ColliderData.h -- the DATA half of the old world/Collider.h: Bounds, PhysicsMaterial, Collider, PhysicsBody, FixedUpdateAccumulator,
// CollisionInfo ... (what Node3D embeds). Moved verbatim so nodes/, render/ and animation/ need no world/ include.
// The registry + query engine (CollisionWorld, Physics::) stays in world/Collider.h, which includes this file.
#include <chrono>
#include "foundation/PhysicsDefaults.h"   // kDefaultGravity
#include "math/Geometry.h"            // ColTri
// =============================================================================
// world/Collider.h  —  Unity-style Collision + Physics System  (TDWorld)
// =============================================================================
//
// WHY JITTER HAPPENS AT WALK/SPRINT SPEED (root cause):
//   When physics and rendering run at the same variable dt, large positional
//   corrections land mid-frame and the eye sees them as oscillation that
//   grows with velocity (because more penetration = bigger correction = bigger
//   visible snap).
//
// THE FIX — Unity's exact three-layer architecture:
//   Layer 1 — Fixed timestep (FIXED_TIMESTEP = 0.02 s, 50 Hz).
//             fixedUpdate() runs only in steps of exactly this size.
//             Each step the penetration depth is bounded by how far the body
//             can travel in 0.02 s → small corrections → no oscillation.
//
//   Layer 2 — Two-snapshot interpolation on every PhysicsBody.
//             At the END of each fixed step: previousState ← currentState.
//             At the START of each fixed step: currentState ← new position.
//             render() calls GetInterpolationAlpha() → lerps prev→current
//             so the rendered position is always smooth regardless of FPS.
//
//   Layer 3 — Sub-stepped Gauss-Seidel within each fixed step (12 passes).
//             Because the step is small the GS converges in fewer iterations,
//             and PUSH_SCALE < 1 prevents per-iteration overshoot.
//
// API is identical to Unity:
//   Physics::Raycast, SphereCast, CapsuleCast, BoxCast, LineCast
//   Physics::CheckSphere, CheckCapsule, CheckBox
//   Physics::OverlapSphere, OverlapCapsule, OverlapBox
//   Physics::gravity, Physics::fixedDeltaTime
//   InterpolationMode::None | Interpolate | Extrapolate
//   PhysicsBody  (Rigidbody-equivalent: velocity, isGrounded, GetRenderPosition)
//   CollisionWorld::ResolveCapsuleVsMesh
//   CollisionWorld::CollideAndSlide
// =============================================================================

#include "math/Vectors.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

struct Node3D;   // nodes/Nodes.h (global namespace)

namespace TDWorld {

// ─────────────────────────────────────────────────────────────────────────────
// Physics timing constants  (Unity defaults)
// ─────────────────────────────────────────────────────────────────────────────
static constexpr float FIXED_TIMESTEP     = 0.02f;   // 50 Hz
static constexpr int   MAX_FIXED_STEPS    = 8;       // spiral-of-death cap
// Gap the character's capsule keeps from surfaces. Runtime value (engine_config.toml player.skinWidth, default 3 cm): 0.5 cm was
// so tight that sweep and depenetration fought over the same boundary (the 'jiggle' against walls).
inline float gSkinWidth = 0.03f;
#define SKIN_WIDTH (TDWorld::gSkinWidth)
static constexpr float PUSH_SCALE         = 0.50f;   // low under-relax — kills oscillation on asymmetric mesh seams
static constexpr float FINAL_PUSH         = 1.00f;   // last pass: snap fully flush to surface
static constexpr float MIN_DEPTH          = 0.001f;  // ignore sub-mm contacts
static constexpr float STEP_HEIGHT        = 0.30f;   // auto step-climb max
static constexpr int   MAX_GS_PASSES      = 8;       // more passes needed at lower PUSH_SCALE for full convergence
static constexpr int   MAX_COLLIDERS_REG  = 256;
static constexpr int   MAX_CONTACTS_WLD   = 96;

// ─────────────────────────────────────────────────────────────────────────────
// InterpolationMode  (Rigidbody.interpolation)
// ─────────────────────────────────────────────────────────────────────────────
enum class InterpolationMode {
    None,        // render pos = physics pos (may judder at low FPS)
    Interpolate, // lerp prev→current by alpha  (smooth, 1 fixed-step lag)
    Extrapolate  // extrapolate ahead by velocity (zero lag, may overshoot)
};

// ─────────────────────────────────────────────────────────────────────────────
// PhysicsMaterial
// ─────────────────────────────────────────────────────────────────────────────
struct PhysicsMaterial {
    float dynamicFriction  = 0.6f;
    float staticFriction   = 0.6f;
    float bounciness       = 0.0f;
    enum class CombineMode { Average, Minimum, Maximum, Multiply };
    CombineMode frictionCombine = CombineMode::Average;
    CombineMode bounceCombine   = CombineMode::Average;
};

// ─────────────────────────────────────────────────────────────────────────────
// Bounds  (Unity-style AABB)
// ─────────────────────────────────────────────────────────────────────────────
struct Bounds {
    Vector3 center;
    Vector3 extents;   // half-sizes  (Unity: size = extents * 2)

    Bounds() : center(Vector3::Zero()), extents(Vector3::Zero()) {}
    Bounds(const Vector3& c, const Vector3& size)
        : center(c), extents(size * 0.5f) {}

    Vector3 Size()  const { return extents * 2.f; }
    Vector3 Min()   const { return center - extents; }
    Vector3 Max()   const { return center + extents; }

    void Expand(float a) {
        float h = a * 0.5f;
        extents.x += h; extents.y += h; extents.z += h;
        if (extents.x < 0.f) extents.x = 0.f;
        if (extents.y < 0.f) extents.y = 0.f;
        if (extents.z < 0.f) extents.z = 0.f;
    }
    void Expand(const Vector3& v) {
        extents.x += fabsf(v.x)*0.5f;
        extents.y += fabsf(v.y)*0.5f;
        extents.z += fabsf(v.z)*0.5f;
    }
    void Encapsulate(const Vector3& p) {
        Vector3 mn=Vector3::Min(Min(),p), mx=Vector3::Max(Max(),p);
        center=(mn+mx)*0.5f; extents=(mx-mn)*0.5f;
    }
    void Encapsulate(const Bounds& b) { Encapsulate(b.Min()); Encapsulate(b.Max()); }

    bool Contains  (const Vector3& p) const {
        Vector3 d=p-center;
        return fabsf(d.x)<=extents.x && fabsf(d.y)<=extents.y && fabsf(d.z)<=extents.z;
    }
    bool Intersects(const Bounds& o) const {
        return fabsf(center.x-o.center.x)<=extents.x+o.extents.x &&
               fabsf(center.y-o.center.y)<=extents.y+o.extents.y &&
               fabsf(center.z-o.center.z)<=extents.z+o.extents.z;
    }
    Vector3 ClosestPoint(const Vector3& p) const {
        Vector3 mn=Min(),mx=Max();
        auto cl=[](float v,float lo,float hi){return v<lo?lo:(v>hi?hi:v);};
        return {cl(p.x,mn.x,mx.x),cl(p.y,mn.y,mx.y),cl(p.z,mn.z,mx.z)};
    }
    float SqrDistance(const Vector3& p) const {
        float sq=0.f; Vector3 mn=Min(),mx=Max();
        auto ax=[&](float pv,float lo,float hi){
            if (pv<lo) sq+=(pv-lo)*(pv-lo);
            else if (pv>hi) sq+=(pv-hi)*(pv-hi);
        };
        ax(p.x,mn.x,mx.x); ax(p.y,mn.y,mx.y); ax(p.z,mn.z,mx.z);
        return sq;
    }
    bool IntersectRay(const Vector3& o, const Vector3& d,
                      float maxDist, float* outT=nullptr) const
    {
        Vector3 mn=Min(),mx=Max();
        float tmin=0.f, tmax=maxDist;
        for (int i=0;i<3;i++) {
            float di=(&d.x)[i], oi=(&o.x)[i];
            float lo=(&mn.x)[i], hi=(&mx.x)[i];
            if (fabsf(di)<1e-9f) { if (oi<lo||oi>hi) return false; }
            else {
                float t1=(lo-oi)/di, t2=(hi-oi)/di;
                if (t1>t2) { float tmp=t1;t1=t2;t2=tmp; }
                if (t1>tmin) tmin=t1;
                if (t2<tmax) tmax=t2;
                if (tmin>tmax) return false;
            }
        }
        if (outT) *outT=tmin;
        return true;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// RaycastHit
// ─────────────────────────────────────────────────────────────────────────────
struct Collider;

struct RaycastHit {
    Vector3   point    = Vector3::Zero();
    Vector3   normal   = Vector3::Up();
    float     distance = 0.f;
    Collider* collider = nullptr;
    bool      valid    = false;
};

// ─────────────────────────────────────────────────────────────────────────────
// CollisionInfo  -  one contact, handed to OnCollision* / OnTrigger* and returned by MoveAndCollide / GetSlideCollision
// ?????????????????????????????????????????????????????????????????????????????
struct CollisionInfo {
    ::Node3D* other   = nullptr;          // the other node involved (null: static world geometry)
    Vector3   point   = Vector3::Zero();  // contact point
    Vector3   normal  = Vector3::Up();    // contact normal, pointing away from `other`
    Vector3   relativeVelocity = Vector3::Zero();   // this node's velocity minus the other's
    float     impulse = 0.f;
};

// ?????????????????????????????????????????????????????????????????????????????
// ColTri — world-space triangle for mesh/character solver
// ─────────────────────────────────────────────────────────────────────────────
// ColTri now lives in math/Geometry.h (included above)

// ─────────────────────────────────────────────────────────────────────────────
// Collider component
// ─────────────────────────────────────────────────────────────────────────────
enum class ColliderShape { Box, Sphere, Capsule, Mesh };

struct Collider {
    ColliderShape shape      = ColliderShape::Box;
    Vector3       center     = Vector3::Zero();
    bool          isTrigger  = false;
    bool          enabled    = true;
    Vector3       size       = Vector3::One();   // Box
    float         radius     = 0.5f;             // Sphere / Capsule
    float         height     = 2.0f;             // Capsule
    int           direction  = 1;                // Capsule axis 0=X 1=Y 2=Z
    PhysicsMaterial material;
    int           layer      = 0;                // 0..31: which layer this collider is on
    int           mask       = -1;               // bit i set = collides with / reports layer i (all layers by default)
    ::Node3D*     owner      = nullptr;          // the node this collider belongs to (queries hand it back to scripts)
    // Owner world state — set by world/*.cpp each fixedUpdate
    Vector3       worldPos   = Vector3::Zero();
    Vector3       worldScale = Vector3::One();

    Bounds GetBounds() const {
        Vector3 ws=worldPos+center;
        switch (shape) {
        case ColliderShape::Sphere:
            return Bounds(ws,Vector3(radius,radius,radius)*2.f);
        case ColliderShape::Capsule: {
            float r=radius, hh=height*0.5f;
            if (direction==0) return Bounds(ws,{hh*2.f,r*2.f,r*2.f});
            if (direction==2) return Bounds(ws,{r*2.f,r*2.f,hh*2.f});
            return Bounds(ws,{r*2.f,hh*2.f,r*2.f});
        }
        default:
            return Bounds(ws,Vector3::Scale(size,worldScale));
        }
    }
    void GetCapsulePoints(Vector3& p0, Vector3& p1) const {
        float hh=height*0.5f-radius; if (hh<0.f) hh=0.f;
        Vector3 ws=worldPos+center;
        Vector3 ax=(direction==0)?Vector3::Right():(direction==2)?Vector3::Back():Vector3::Up();
        p0=ws-ax*hh; p1=ws+ax*hh;
    }
    Vector3 ClosestPoint(const Vector3& p) const {
        switch (shape) {
        case ColliderShape::Sphere: {
            Vector3 d=p-(worldPos+center); float l=d.Magnitude();
            return (worldPos+center)+(l>1e-6f?d*(radius/l):Vector3::Up()*radius);
        }
        case ColliderShape::Capsule: {
            Vector3 p0,p1; GetCapsulePoints(p0,p1);
            Vector3 ab=p1-p0; float l2=ab.SqrMagnitude();
            float t=(l2<1e-10f)?0.f:Vector3::Dot(p-p0,ab)/l2;
            if (t<0.f) t=0.f; else if (t>1.f) t=1.f;
            Vector3 axP=p0+ab*t; Vector3 d=p-axP; float l=d.Magnitude();
            return axP+(l>1e-6f?d*(radius/l):Vector3::Up()*radius);
        }
        default: return GetBounds().ClosestPoint(p);
        }
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// TransformState — one snapshot of position + rotation (Euler°)
// ─────────────────────────────────────────────────────────────────────────────
struct TransformState {
    Vector3 position = Vector3::Zero();
    Vector3 rotation = Vector3::Zero();

    static TransformState Lerp(const TransformState& a,
                                const TransformState& b, float t)
    {
        TransformState s;
        s.position = Vector3::Lerp(a.position, b.position, t);
        for (int i=0;i<3;i++) {
            float diff=(&b.rotation.x)[i]-(&a.rotation.x)[i];
            while (diff> 180.f) diff-=360.f;
            while (diff<-180.f) diff+=360.f;
            (&s.rotation.x)[i]=(&a.rotation.x)[i]+diff*t;
        }
        return s;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// PhysicsBody — Unity Rigidbody equivalent for character nodes
// ─────────────────────────────────────────────────────────────────────────────
struct PhysicsBody {
    // ── Physics state (written only by fixedUpdate) ───────────────────────
    Vector3           position     = Vector3::Zero();
    Vector3           velocity     = Vector3::Zero(); // XZ lateral (world space)
    float             velY         = 0.f;             // vertical component
    bool              isGrounded   = false;

    // ── Interpolation ─────────────────────────────────────────────────────
    TransformState    previousState;    // end of (n-1)th fixed step
    TransformState    currentState;     // end of nth fixed step
    InterpolationMode interpolation = InterpolationMode::Interpolate;

    // Call once after first placement to prime previousState
    void InitState(const Vector3& pos, const Vector3& rot = Vector3::Zero()) {
        currentState.position = pos;
        currentState.rotation = rot;
        previousState = currentState;
        position = pos;
    }

    // Call at END of each fixed step after position has been resolved
    void CommitState(const Vector3& pos, const Vector3& rot = Vector3::Zero()) {
        previousState = currentState;
        currentState.position = pos;
        currentState.rotation = rot;
        position = pos;
    }

    // Smoothed render position — call from render() with GetInterpolationAlpha()
    Vector3 GetRenderPosition(float alpha) const {
        switch (interpolation) {
        case InterpolationMode::None:
            return currentState.position;
        case InterpolationMode::Interpolate:
            return Vector3::Lerp(previousState.position, currentState.position, alpha);
        case InterpolationMode::Extrapolate:
            // project one fixed step ahead; alpha maps [0,1] → [0, FIXED_TIMESTEP]
            return currentState.position + (velocity + Vector3(0, velY, 0)) * (alpha * FIXED_TIMESTEP);
        }
        return currentState.position;
    }

    // Smoothed render rotation
    Vector3 GetRenderRotation(float alpha) const {
        if (interpolation == InterpolationMode::None)
            return currentState.rotation;
        return TransformState::Lerp(previousState, currentState, alpha).rotation;
    }

    // Unity-style: AddForce — accumulate velocity (mass = 1)
    void AddForce(const Vector3& force) {
        velocity += Vector3(force.x, 0.f, force.z);
        velY     += force.y;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// FixedUpdateAccumulator
// Converts variable render dt into an integer number of fixed steps + alpha.
// Usage:
//   auto& acc = GetFixedUpdateAccumulator();
//   int steps = acc.Advance(dt);          // call once per render frame
//   for (int i=0;i<steps;i++) fixedUpdate();
//   float alpha = acc.Alpha();            // use in render() for lerp
// ─────────────────────────────────────────────────────────────────────────────
struct FixedUpdateAccumulator {
    float accumulator = 0.f;
    float alpha       = 0.f;
    bool  synced      = false;
    std::chrono::steady_clock::time_point stamp{};

    int Advance(float dt) {
        accumulator += dt;
        // Clamp spiral-of-death (e.g. returning from background)
        float maxAcc = FIXED_TIMESTEP * MAX_FIXED_STEPS;
        if (accumulator > maxAcc) accumulator = maxAcc;

        int steps = 0;
        while (accumulator >= FIXED_TIMESTEP && steps < MAX_FIXED_STEPS) {
            accumulator -= FIXED_TIMESTEP;
            steps++;
        }
        // Alpha = fraction into the NEXT fixed step.
        // render() lerps previousState → currentState by alpha.
        alpha = accumulator / FIXED_TIMESTEP;
        return steps;
    }

    // The simulation thread (app/AndroidEntry.cpp simTick) owns the fixed-step loop and tells us how much time is left in
    // its accumulator after the last step. Alpha is then that remainder PLUS the wall time since, so a display faster than
    // the sim (90 / 120 Hz) still gets a new interpolated pose every frame. Before this, a second, independent accumulator
    // produced alpha: its phase against the real commits was arbitrary, which drew every moving thing on a 20 ms sawtooth
    // (the rig and the world "oscillating" against each other).
    void Sync(float accumulatorSeconds) {
        accumulator = accumulatorSeconds;
        stamp = std::chrono::steady_clock::now();
        synced = true;
        alpha = accumulator / FIXED_TIMESTEP;
    }
    float Alpha() const {
        if (!synced) return alpha;
        float el = std::chrono::duration<float>(std::chrono::steady_clock::now() - stamp).count();
        float a = (accumulator + el) / FIXED_TIMESTEP;
        return a < 0.f ? 0.f : (a > 1.f ? 1.f : a);
    }

    // Reset after a long pause to prevent burst of steps
    void Reset() { accumulator = 0.f; alpha = 0.f; synced = false; }
};

} // namespace TDWorld
