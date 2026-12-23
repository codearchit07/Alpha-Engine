// =============================================================================
// Runtime/PhysicsBindings.cpp  -  see PhysicsBindings.h
// =============================================================================
#include "Runtime/PhysicsBindings.h"
#include "Runtime/ScriptAPI.h"
#include "foundation/EngineSettings.h"   // kDefaultGravity (was transitive via Collider.h)
#include <vector>
#define TAG "PhysicsBindings"
#include "foundation/Log.h"

using TDWorld::Vector3;

namespace {
Vector3 tv(const SVec3& v) { return Vector3(v.x, v.y, v.z); }
}

namespace PhysicsBindings {

// ---- collider configuration ------------------------------------------------
void  SetEnabled(Collision3D* c, bool e)      { if (c) c->collider.enabled = e; }
bool  IsEnabled (Collision3D* c)              { return c && c->collider.enabled; }
void  SetIsTrigger(Collision3D* c, bool t)    { if (c) c->collider.isTrigger = t; }
bool  IsTrigger (Collision3D* c)              { return c && c->collider.isTrigger; }
void  SetCenter(Collision3D* c, const SVec3& v) { if (c) c->collider.center = tv(v); }
SVec3 GetCenter(Collision3D* c)               { return c ? SVec3(c->collider.center) : SVec3(); }
void  SetLayer (Collision3D* c, int l)        { if (c) c->collider.layer = l < 0 ? 0 : (l > 31 ? 31 : l); }
int   GetLayer (Collision3D* c)               { return c ? c->collider.layer : 0; }
void  SetCollisionMask(Collision3D* c, int m) { if (c) c->collider.mask = m; }
int   GetCollisionMask(Collision3D* c)        { return c ? c->collider.mask : -1; }
void  SetMaterial(Collision3D* c, const SMaterial& m) {
    if (!c) return;
    c->collider.material.dynamicFriction = m.friction; c->collider.material.staticFriction = m.friction;
    c->collider.material.bounciness = m.bounciness;
}
SMaterial GetMaterial(Collision3D* c)         { return c ? SMaterial(c->collider.material.dynamicFriction, c->collider.material.bounciness) : SMaterial(); }
SBounds GetBounds(Collision3D* c) {
    if (!c) return SBounds();
    c->collider.owner = c;
    c->collider.worldPos = c->GetWorldPosition3D();
    c->collider.worldScale = Vector3(c->transform.scale.x, c->transform.scale.y, c->transform.scale.z);
    TDWorld::Bounds b = c->collider.GetBounds();
    return SBounds(SVec3(b.center), SVec3(b.Size()));
}
void  SetFriction  (Collision3D* c, float v)  { if (c) c->collider.material.dynamicFriction = c->collider.material.staticFriction = v < 0.f ? 0.f : v; }
float GetFriction  (Collision3D* c)           { return c ? c->collider.material.dynamicFriction : 0.f; }
void  SetBounciness(Collision3D* c, float v)  { if (c) c->collider.material.bounciness = v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }
float GetBounciness(Collision3D* c)           { return c ? c->collider.material.bounciness : 0.f; }

// ---- rigidbody --------------------------------------------------------------
void  SetAngularVelocity(Collision3D* c, const SVec3& v) { TDWorld::rbSetAngularVelocity(c, tv(v)); }
SVec3 GetAngularVelocity(Collision3D* c)                  { return c ? SVec3(c->angVel) : SVec3(); }
void  SetMass(Collision3D* c, float m)                    { if (c) c->mass = m > 0.0001f ? m : 0.0001f; }
float GetMass(Collision3D* c)                             { return c ? c->mass : 0.f; }
void  SetGravityEnabled(Collision3D* c, bool e)           { if (c) c->useGravity = e; }
void  SetKinematic(Collision3D* c, bool e) {
    if (!c) return;
    c->kinematic = e;
    if (e) { c->velocity = Vector3::Zero(); c->angVel = Vector3::Zero(); c->forceAcc = c->torqueAcc = Vector3::Zero(); }
}
void  ClearForces(Collision3D* c)                         { TDWorld::rbClearForces(c); }
void  SetLinearDamping (Collision3D* c, float d)          { if (c) c->linearDamping  = d < 0.f ? 0.f : d; }
float GetLinearDamping (Collision3D* c)                   { return c ? c->linearDamping : 0.f; }
void  SetAngularDamping(Collision3D* c, float d)          { if (c) c->angularDamping = d < 0.f ? 0.f : d; }
float GetAngularDamping(Collision3D* c)                   { return c ? c->angularDamping : 0.f; }

// ---- CollisionInfo ----------------------------------------------------------
Node3D* InfoGetNode   (TDWorld::CollisionInfo* i)          { return i ? i->other : nullptr; }
SVec3   InfoGetPoint  (TDWorld::CollisionInfo* i)          { return i ? SVec3(i->point) : SVec3(); }
SVec3   InfoGetNormal (TDWorld::CollisionInfo* i)          { return i ? SVec3(i->normal) : SVec3(0, 1, 0); }
SVec3   InfoGetRelativeVelocity(TDWorld::CollisionInfo* i) { return i ? SVec3(i->relativeVelocity) : SVec3(); }
float   InfoGetImpulse(TDWorld::CollisionInfo* i)          { return i ? i->impulse : 0.f; }

// ---- ScriptAPI side ----------------------------------------------------------
namespace {
using ScriptAPI::Type; using ScriptAPI::Call;

TDWorld::PhysicsHit gHit;                     // the last single-hit query (Raycast / SphereCast / BoxCast)
constexpr int MAX_ALL = 32;
TDWorld::PhysicsHit gAll[MAX_ALL]; int gAllN = 0;   // the last RaycastAll
SVec3 sv3(const Vector3& v) { return SVec3(v); }
ScriptAPI::Vec3 sv(const Vector3& v) { return ScriptAPI::Vec3{v.x, v.y, v.z}; }
Vector3 tvec(const ScriptAPI::Vec3& v) { return Vector3(v.x, v.y, v.z); }
int maskArg(Call& c, int i) { return c.ArgCount() > i ? c.GetInt(i) : -1; }

void returnNodes(Call& c, const std::vector<Node3D*>& n) { c.ReturnObjects("Node3D", n); }
}

void registerAll() {
    using Param = ScriptAPI::Param;
    // Raycast(origin, dir, maxDist [, layerMask [, ignore]]) -> bool ; details through Hit*() (HitNode() is the collider's node).
    // One ray: the nearest collider or world triangle it meets. Trigger colliders are hit too (a character's head / body hit-boxes are
    // triggers on their own layers), `layerMask` picks the layers, `ignore` skips that node and everything below it (the shooter).
    auto raycast = [](Call& c) {
        Node3D* ignore = c.ArgCount() > 4 ? c.GetNode(4) : nullptr;
        c.ReturnBool(TDWorld::physRaycast(tvec(c.GetVec3(0)), tvec(c.GetVec3(1)), c.GetFloat(2), gHit, maskArg(c, 3), ignore, true));
    };
    ScriptAPI::BindStatic("Physics", "Raycast", Type::Bool, {{Type::Vec3, "origin"}, {Type::Vec3, "dir"}, {Type::Float, "maxDist"}}, raycast);
    ScriptAPI::BindStatic("Physics", "Raycast", Type::Bool, {{Type::Vec3, "origin"}, {Type::Vec3, "dir"}, {Type::Float, "maxDist"}, {Type::Int, "layerMask"}}, raycast);
    ScriptAPI::BindStatic("Physics", "Raycast", Type::Bool, {{Type::Vec3, "origin"}, {Type::Vec3, "dir"}, {Type::Float, "maxDist"}, {Type::Int, "layerMask"}, {Type::Node, "ignore"}}, raycast);

    // RaycastAll(origin, dir, maxDist [, layerMask]) -> the nodes hit, nearest first
    auto raycastAll = [](Call& c) {
        gAllN = TDWorld::physRaycastAll(tvec(c.GetVec3(0)), tvec(c.GetVec3(1)), c.GetFloat(2), gAll, MAX_ALL, maskArg(c, 3));
        std::vector<Node3D*> nodes;
        for (int i = 0; i < gAllN; i++) if (gAll[i].node) nodes.push_back(gAll[i].node);
        returnNodes(c, nodes);
    };
    ScriptAPI::BindStatic("Physics", "RaycastAll", Type::Object, {{Type::Vec3, "origin"}, {Type::Vec3, "dir"}, {Type::Float, "maxDist"}}, raycastAll, "Node3D[]");
    ScriptAPI::BindStatic("Physics", "RaycastAll", Type::Object, {{Type::Vec3, "origin"}, {Type::Vec3, "dir"}, {Type::Float, "maxDist"}, {Type::Int, "layerMask"}}, raycastAll, "Node3D[]");

    // SphereCast(origin, radius, dir, maxDist [, layerMask]) / BoxCast(center, halfExtents, dir, maxDist [, layerMask]) -> bool
    auto sphereCast = [](Call& c) { c.ReturnBool(TDWorld::physSphereCast(tvec(c.GetVec3(0)), c.GetFloat(1), tvec(c.GetVec3(2)), c.GetFloat(3), gHit, maskArg(c, 4))); };
    ScriptAPI::BindStatic("Physics", "SphereCast", Type::Bool, {{Type::Vec3, "origin"}, {Type::Float, "radius"}, {Type::Vec3, "dir"}, {Type::Float, "maxDist"}}, sphereCast);
    ScriptAPI::BindStatic("Physics", "SphereCast", Type::Bool, {{Type::Vec3, "origin"}, {Type::Float, "radius"}, {Type::Vec3, "dir"}, {Type::Float, "maxDist"}, {Type::Int, "layerMask"}}, sphereCast);
    auto boxCast = [](Call& c) { c.ReturnBool(TDWorld::physBoxCast(tvec(c.GetVec3(0)), tvec(c.GetVec3(1)), tvec(c.GetVec3(2)), c.GetFloat(3), gHit, maskArg(c, 4))); };
    ScriptAPI::BindStatic("Physics", "BoxCast", Type::Bool, {{Type::Vec3, "center"}, {Type::Vec3, "halfExtents"}, {Type::Vec3, "dir"}, {Type::Float, "maxDist"}}, boxCast);
    ScriptAPI::BindStatic("Physics", "BoxCast", Type::Bool, {{Type::Vec3, "center"}, {Type::Vec3, "halfExtents"}, {Type::Vec3, "dir"}, {Type::Float, "maxDist"}, {Type::Int, "layerMask"}}, boxCast);

    // CheckSphere(center, radius [, layerMask]) / CheckBox(center, halfExtents [, layerMask]) -> bool
    auto checkSphere = [](Call& c) { c.ReturnBool(TDWorld::physCheckSphere(tvec(c.GetVec3(0)), c.GetFloat(1), maskArg(c, 2))); };
    ScriptAPI::BindStatic("Physics", "CheckSphere", Type::Bool, {{Type::Vec3, "center"}, {Type::Float, "radius"}}, checkSphere);
    ScriptAPI::BindStatic("Physics", "CheckSphere", Type::Bool, {{Type::Vec3, "center"}, {Type::Float, "radius"}, {Type::Int, "layerMask"}}, checkSphere);
    auto checkBox = [](Call& c) { c.ReturnBool(TDWorld::physCheckBox(tvec(c.GetVec3(0)), tvec(c.GetVec3(1)), maskArg(c, 2))); };
    ScriptAPI::BindStatic("Physics", "CheckBox", Type::Bool, {{Type::Vec3, "center"}, {Type::Vec3, "halfExtents"}}, checkBox);
    ScriptAPI::BindStatic("Physics", "CheckBox", Type::Bool, {{Type::Vec3, "center"}, {Type::Vec3, "halfExtents"}, {Type::Int, "layerMask"}}, checkBox);

    // OverlapSphere(center, radius [, layerMask]) / OverlapBox(center, halfExtents [, layerMask]) -> the nodes touching it
    auto overlapSphere = [](Call& c) {
        Node3D* out[64]; int n = TDWorld::physOverlapSphere(tvec(c.GetVec3(0)), c.GetFloat(1), out, 64, maskArg(c, 2));
        returnNodes(c, std::vector<Node3D*>(out, out + n));
    };
    ScriptAPI::BindStatic("Physics", "OverlapSphere", Type::Object, {{Type::Vec3, "center"}, {Type::Float, "radius"}}, overlapSphere, "Node3D[]");
    ScriptAPI::BindStatic("Physics", "OverlapSphere", Type::Object, {{Type::Vec3, "center"}, {Type::Float, "radius"}, {Type::Int, "layerMask"}}, overlapSphere, "Node3D[]");
    auto overlapBox = [](Call& c) {
        Node3D* out[64]; int n = TDWorld::physOverlapBox(tvec(c.GetVec3(0)), tvec(c.GetVec3(1)), out, 64, maskArg(c, 2));
        returnNodes(c, std::vector<Node3D*>(out, out + n));
    };
    ScriptAPI::BindStatic("Physics", "OverlapBox", Type::Object, {{Type::Vec3, "center"}, {Type::Vec3, "halfExtents"}}, overlapBox, "Node3D[]");
    ScriptAPI::BindStatic("Physics", "OverlapBox", Type::Object, {{Type::Vec3, "center"}, {Type::Vec3, "halfExtents"}, {Type::Int, "layerMask"}}, overlapBox, "Node3D[]");


    // details of the last Raycast / SphereCast / BoxCast
    ScriptAPI::BindStatic("Physics", "HitPoint",    Type::Vec3,  {}, [](Call& c) { c.ReturnVec3(sv(gHit.point)); });
    ScriptAPI::BindStatic("Physics", "HitNormal",   Type::Vec3,  {}, [](Call& c) { c.ReturnVec3(sv(gHit.normal)); });
    ScriptAPI::BindStatic("Physics", "HitDistance", Type::Float, {}, [](Call& c) { c.ReturnFloat(gHit.distance); });
    ScriptAPI::BindStatic("Physics", "HitNode",     Type::Node,  {}, [](Call& c) { c.ReturnNode(gHit.node); });
    ScriptAPI::BindStatic("Physics", "Gravity",     Type::Float, {}, [](Call& c) { c.ReturnFloat(kDefaultGravity); });

    // AddForce(force) / AddForce(force, ForceMode) and AddTorque(torque) / AddTorque(torque, ForceMode): one native each,
    // dispatching on how many arguments the script passed (the VM links natives by name, not by arity).
    auto addForce = [](Call& c) {
        Collision3D* col = as<Collision3D>(c.Self());
        TDWorld::ForceMode mode = c.ArgCount() > 1 ? (TDWorld::ForceMode)c.GetInt(1) : TDWorld::ForceMode::Force;
        TDWorld::rbAddForce(col, tvec(c.GetVec3(0)), mode);
    };
    ScriptAPI::BindMethod("Collision3D", "AddForce", Type::Void, {{Type::Vec3, "force"}}, addForce);
    ScriptAPI::BindMethod("Collision3D", "AddForce", Type::Void, {{Type::Vec3, "force"}, {Type::Int, "mode"}}, addForce);
    auto addTorque = [](Call& c) {
        Collision3D* col = as<Collision3D>(c.Self());
        TDWorld::ForceMode mode = c.ArgCount() > 1 ? (TDWorld::ForceMode)c.GetInt(1) : TDWorld::ForceMode::Force;
        TDWorld::rbAddTorque(col, tvec(c.GetVec3(0)), mode);
    };
    ScriptAPI::BindMethod("Collision3D", "AddTorque", Type::Void, {{Type::Vec3, "torque"}}, addTorque);
    ScriptAPI::BindMethod("Collision3D", "AddTorque", Type::Void, {{Type::Vec3, "torque"}, {Type::Int, "mode"}}, addTorque);
}

}  // namespace PhysicsBindings
