// Runtime/Binding.cpp - Class::bindClass / bindBase / bindProperty / bindMethod for every native class.
// (The VM's own binding API: vm/gs_regbindings.h. Free functions take the native object first and validate it.)
#include <cstring>
#include "Binding.h"
#include "ScriptAPI.h"
#include "vm/gs_regbindings.h"
#include "StructCodec.h"     // Vector3 / Bounds / PhysicsMaterial are G# structs: must precede every marshalTo/FromValue use
#include "Vector3Bindings.h"
#include "PhysicsBindings.h"
#include "TransformBindings.h"
#include "NodeObjectBindings.h"
#include "Node3DBindings.h"
#include "Mesh3DBindings.h"
#include "Collision3DBindings.h"
#include "Character3DBindings.h"
#include "Camera3DBindings.h"
#include "Line3DBindings.h"
#define TAG "Bindings"
#include "foundation/Log.h"

namespace {

// A node struct as a script class: the class itself, the REAL type a Node3D* turns out to be when it reaches a script,
// and the GetComponent<T>() predicate. The script-side name must equal the struct's NodeType name.
template<class T> void bindNodeClass(const char* name) {
    if (strcmp(name, T::Type.name) != 0) LOGE("bindNodeClass: script name '%s' != struct '%s'", name, T::Type.name);
    Class::bindClass<T>(name);
    Class::bindDynamicType<T>([](const T* n) { return n->type->name; });
    ScriptAPI::BindComponentType(name, [](Node3D* n) { return n && n->is<T>(); });
}

} // namespace

// Vector3 / Bounds / PhysicsMaterial are G# `struct`s declared in assets/api/*.gs (value types, no native binding):
// Runtime/StructCodec.h converts them at the native boundary. Nothing to register here.
void Bind_Vector3() {}

void Bind_Transform() {
    using namespace TransformBindings;
    Class::bindClass<TDWorld::Transform>("Transform");
    Class::bindProperty<TDWorld::Transform, SVec3>("Position", &GetPosition, &SetPosition);
    Class::bindProperty<TDWorld::Transform, SVec3>("Rotation", &GetRotation, &SetRotation);
    Class::bindProperty<TDWorld::Transform, SVec3>("Scale",    &GetScale,    &SetScale);
    Class::bindMethod(dec_Method("Translate", "(Vector3)->void"), &Translate);
    Class::bindMethod(dec_Method("Rotate",    "(Vector3)->void"), &Rotate);
    Class::bindMethod(dec_Method("LookAt",    "(Vector3)->void"), &LookAt);
    Class::bindMethod(dec_Method("Forward",   "()->Vector3"),     &Forward);
    Class::bindMethod(dec_Method("Right",     "()->Vector3"),     &Right);
    Class::bindMethod(dec_Method("Up",        "()->Vector3"),     &Up);
}

// NodeObject: the root of Node3D and View. Registered first (bases first); View is bound as a UI class in UIBindings.cpp.
void Bind_NodeObject() {
    using namespace NodeObjectBindings;
    Class::bindClass<NodeObject>("NodeObject");
    Class::bindDynamicType<NodeObject>([](const NodeObject* n) { return n->type->name; });
    Class::bindProperty<NodeObject, std::string>("Name", &GetName, &SetName);
    Class::bindProperty<NodeObject, bool>("Active", &GetActive, &SetActive);
    Class::bindProperty<NodeObject, std::string>("TypeName", &GetTypeName);
}

void Bind_Node3D() {
    using namespace Node3DBindings;
    bindNodeClass<Node3D>("Node3D");
    Class::bindBase<Node3D, NodeObject>();
    Class::bindProperty<Node3D, int>("Id", &GetId);
    Class::bindProperty<Node3D, TDWorld::Transform*>("Transform", &GetTransform);
    Class::bindMethod(dec_Method("Parent",      "()->Node3D"),       &Parent);
    Class::bindProperty<Node3D, bool>("InheritRotation", &GetInheritRotation, &SetInheritRotation);
    Class::bindProperty<Node3D, SVec3>("WorldPosition", &GetWorldPosition, &SetWorldPosition);
    Class::bindProperty<Node3D, SVec3>("Velocity", &GetVel, &SetVel);
    Class::bindProperty<Node3D, SVec3>("WorldRotation", &GetWorldRotation, &SetWorldRotation);
    Class::bindMethod(dec_Method("ChildCount",  "()->int"),          &ChildCount);
    Class::bindMethod(dec_Method("Child",       "(int)->Node3D"),    &Child);
    Class::bindMethod(dec_Method("AddScript",   "(cstring)->bool"),  &AddScript);
    Class::bindMethod(dec_Method("SendMessage", "(cstring)->int"),   &SendMessage);
}

void Bind_Mesh3D() {
    using namespace Mesh3DBindings;
    bindNodeClass<Mesh3D>("Mesh3D");
    Class::bindBase<Mesh3D, Node3D>();
    Class::bindMethod(dec_Method("LoadMesh", "(cstring)->bool"), &LoadMesh);
    Class::bindProperty<Mesh3D, bool>("Visible", &GetVisible, &SetVisible);
    Class::bindProperty<Mesh3D, SVec3>("OutlineColor", &GetOutlineColor, &SetOutlineColor);
    Class::bindProperty<Mesh3D, float>("OutlineWidth", &GetOutlineWidth, &SetOutlineWidth);
}

void Bind_Collision3D() {
    using namespace Collision3DBindings;
    bindNodeClass<Collision3D>("Collision3D");
    Class::bindBase<Collision3D, Mesh3D>();
    Class::bindProperty<Collision3D, bool>("HasCollider", &GetHasCollider);
    Class::bindProperty<Collision3D, SVec3>("RenderPosition", &GetRenderPosition);
    Class::bindMethod(dec_Method("AddBox",     "(Vector3)->void"),      &AddBox);
    Class::bindMethod(dec_Method("AddSphere",  "(float)->void"),        &AddSphere);
    Class::bindMethod(dec_Method("AddCapsule", "(float,float)->void"),  &AddCapsule);
    Class::bindMethod(dec_Method("RemoveCollider", "()->void"),         &RemoveCollider);

    // collider configuration (the collider shape is added with AddBox / AddSphere / AddCapsule or in World_Scene.xml)
    using namespace PhysicsBindings;
    Class::bindMethod(dec_Method("SetEnabled",  "(bool)->void"),          &SetEnabled);
    Class::bindMethod(dec_Method("IsEnabled",   "()->bool"),              &IsEnabled);
    Class::bindMethod(dec_Method("SetIsTrigger","(bool)->void"),          &SetIsTrigger);
    Class::bindMethod(dec_Method("IsTrigger",   "()->bool"),              &IsTrigger);
    Class::bindMethod(dec_Method("SetCenter",   "(Vector3)->void"),       &SetCenter);
    Class::bindMethod(dec_Method("GetCenter",   "()->Vector3"),           &GetCenter);
    Class::bindMethod(dec_Method("SetLayer",    "(int)->void"),           &SetLayer);
    Class::bindMethod(dec_Method("GetLayer",    "()->int"),               &GetLayer);
    Class::bindMethod(dec_Method("SetCollisionMask", "(int)->void"),      &SetCollisionMask);
    Class::bindMethod(dec_Method("GetCollisionMask", "()->int"),          &GetCollisionMask);
    Class::bindMethod(dec_Method("SetMaterial", "(PhysicsMaterial)->void"), &SetMaterial);
    Class::bindMethod(dec_Method("GetMaterial", "()->PhysicsMaterial"),   &GetMaterial);
    Class::bindMethod(dec_Method("GetBounds",   "()->Bounds"),            &GetBounds);
    Class::bindMethod(dec_Method("SetFriction",   "(float)->void"),       &SetFriction);
    Class::bindMethod(dec_Method("GetFriction",   "()->float"),           &GetFriction);
    Class::bindMethod(dec_Method("SetBounciness", "(float)->void"),       &SetBounciness);
    Class::bindMethod(dec_Method("GetBounciness", "()->float"),           &GetBounciness);
    // rigidbody (AddForce / AddTorque are bound in PhysicsBindings::registerAll: they take 1 or 2 arguments)
    Class::bindMethod(dec_Method("SetAngularVelocity", "(Vector3)->void"), &SetAngularVelocity);
    Class::bindMethod(dec_Method("GetAngularVelocity", "()->Vector3"),     &GetAngularVelocity);
    Class::bindMethod(dec_Method("SetMass",            "(float)->void"),   &SetMass);
    Class::bindMethod(dec_Method("GetMass",            "()->float"),       &GetMass);
    Class::bindMethod(dec_Method("SetGravityEnabled",  "(bool)->void"),    &SetGravityEnabled);
    Class::bindMethod(dec_Method("SetKinematic",       "(bool)->void"),    &SetKinematic);
    Class::bindMethod(dec_Method("ClearForces",        "()->void"),        &ClearForces);
    Class::bindMethod(dec_Method("SetLinearDamping",   "(float)->void"),   &SetLinearDamping);
    Class::bindMethod(dec_Method("GetLinearDamping",   "()->float"),       &GetLinearDamping);
    Class::bindMethod(dec_Method("SetAngularDamping",  "(float)->void"),   &SetAngularDamping);
    Class::bindMethod(dec_Method("GetAngularDamping",  "()->float"),       &GetAngularDamping);
}

void Bind_StaticBody3D() {
    bindNodeClass<StaticBody3D>("StaticBody3D");
    Class::bindBase<StaticBody3D, Collision3D>();
}

void Bind_Cube3D() {
    bindNodeClass<Cube3D>("Cube3D");
    Class::bindBase<Cube3D, Collision3D>();
}

void Bind_Capsule3D() {
    bindNodeClass<Capsule3D>("Capsule3D");
    Class::bindBase<Capsule3D, Collision3D>();
}

void Bind_Character3D() {
    using namespace Character3DBindings;
    bindNodeClass<Character3D>("Character3D");
    Class::bindBase<Character3D, Collision3D>();
    Class::bindProperty<Character3D, int>("Health", &GetHealth, &SetHealth);
    Class::bindProperty<Character3D, int>("Team",   &GetTeam,   &SetTeam);
    Class::bindProperty<Character3D, float>("Height", &GetHeight);
    Class::bindProperty<Character3D, float>("Radius", &GetRadius);
    Class::bindProperty<Character3D, float>("StepOffset", &GetStepOffset, &SetStepOffset);
    Class::bindProperty<Character3D, bool>("IsDead",   &GetIsDead);
    Class::bindProperty<Character3D, bool>("IsPlayer", &GetIsPlayer);
    Class::bindProperty<Character3D, bool>("IsAI",     &GetIsAI);
    Class::bindProperty<Character3D, bool>("IsGrounded", &GetIsGrounded, &SetIsGrounded);

    // movement (world/CharacterBody.cpp)
    Class::bindMethod(dec_Method("MoveAndSlide",   "(Vector3)->bool"),            &MoveAndSlide);
    Class::bindMethod(dec_Method("MoveAndCollide", "(Vector3)->CollisionInfo"),   &MoveAndCollide);
    Class::bindMethod(dec_Method("Jump",           "(float)->bool"),              &Jump);
    Class::bindMethod(dec_Method("Teleport",       "(Vector3)->void"),            &Teleport);
    Class::bindMethod(dec_Method("IsOnFloor",      "()->bool"),                   &IsOnFloor);
    Class::bindMethod(dec_Method("PushOut",        "()->bool"),                   &PushOut);
    Class::bindMethod(dec_Method("IsOverlapping",  "()->bool"),                   &IsOverlapping);
    Class::bindMethod(dec_Method("Unstick",        "(float)->bool"),              &Unstick);
    Class::bindMethod(dec_Method("GroundDistance", "(float,float)->float"),       &GroundDistance);
    Class::bindMethod(dec_Method("HeadClearance",  "(float)->float"),             &HeadClearance);
    Class::bindMethod(dec_Method("IsOnWall",       "()->bool"),                   &IsOnWall);
    Class::bindMethod(dec_Method("IsOnCeiling",    "()->bool"),                   &IsOnCeiling);
    Class::bindMethod(dec_Method("GetFloorNormal", "()->Vector3"),                &GetFloorNormal);
    Class::bindMethod(dec_Method("GetLastMotion",  "()->Vector3"),                &GetLastMotion);
    Class::bindMethod(dec_Method("GetRealVelocity","()->Vector3"),                &GetRealVelocity);
    Class::bindMethod(dec_Method("GetSlideCollisionCount", "()->int"),            &GetSlideCollisionCount);
    Class::bindMethod(dec_Method("GetSlideCollision",      "(int)->CollisionInfo"), &GetSlideCollision);
}

void Bind_Camera3D() {
    using namespace Camera3DBindings;
    bindNodeClass<Camera3D>("Camera3D");
    Class::bindBase<Camera3D, Node3D>();
    Class::bindProperty<Camera3D, float>("Yaw",   &GetYaw,   &SetYaw);
    Class::bindProperty<Camera3D, float>("Pitch", &GetPitch, &SetPitch);
    Class::bindProperty<Camera3D, float>("Fov",   &GetFov,   &SetFov);
    Class::bindProperty<Camera3D, float>("Roll",  &GetRoll,  &SetRoll);
    Class::bindProperty<Camera3D, float>("Aspect", &GetAspect);
    Class::bindProperty<Camera3D, float>("EyeHeight",   &GetEyeHeight,   &SetEyeHeight);
    Class::bindProperty<Camera3D, float>("Distance",    &GetDistance,    &SetDistance);
    Class::bindProperty<Camera3D, float>("RightOffset", &GetRightOffset, &SetRightOffset);
    Class::bindMethod(dec_Method("RotateBy",  "(float,float)->void"),  &RotateBy);
    Class::bindMethod(dec_Method("Forward",   "()->Vector3"),          &Forward);
    Class::bindMethod(dec_Method("Shake",     "(float,float)->void"),  &Shake);
    Class::bindMethod(dec_Method("ShakeStep", "(float)->void"),        &ShakeStep);
}

void Bind_Light3D() {
    bindNodeClass<Light3D>("Light3D");
    Class::bindBase<Light3D, Node3D>();
}

void Bind_Line3D() {
    using namespace Line3DBindings;
    bindNodeClass<Line3D>("Line3D");
    Class::bindBase<Line3D, Node3D>();
    Class::bindProperty<Line3D, float>("Width",      &GetWidth,      &SetWidth);
    Class::bindProperty<Line3D, float>("StartWidth", &GetStartWidth, &SetStartWidth);
    Class::bindProperty<Line3D, float>("EndWidth",   &GetEndWidth,   &SetEndWidth);
    Class::bindProperty<Line3D, bool>("Loop",        &GetLoop,       &SetLoop);
    Class::bindProperty<Line3D, bool>("WorldSpace",  &GetWorldSpace, &SetWorldSpace);
    Class::bindProperty<Line3D, bool>("Smooth",      &GetSmooth,     &SetSmooth);
    Class::bindProperty<Line3D, bool>("Gradient",    &GetGradient,   &SetGradient);
    Class::bindProperty<Line3D, int>("TextureMode",  &GetTextureMode, &SetTextureMode);
    Class::bindProperty<Line3D, int>("Alignment",    &GetAlignment,  &SetAlignment);
    Class::bindProperty<Line3D, int>("CapMode",      &GetCapMode,    &SetCapMode);
    Class::bindProperty<Line3D, int>("JoinMode",     &GetJoinMode,   &SetJoinMode);
    Class::bindProperty<Line3D, bool>("Visible",     &GetVisible,    &SetVisible);
    Class::bindProperty<Line3D, bool>("Additive",    &GetAdditive,   &SetAdditive);
    Class::bindProperty<Line3D, bool>("DepthTest",   &GetDepthTest,  &SetDepthTest);
    Class::bindProperty<Line3D, bool>("DepthWrite",  &GetDepthWrite, &SetDepthWrite);
    Class::bindProperty<Line3D, int>("RenderQueue",  &GetRenderQueue, &SetRenderQueue);
    Class::bindProperty<Line3D, bool>("CastShadows", &GetCastShadows, &SetCastShadows);
    Class::bindMethod(dec_Method("PointCount",  "()->int"),                 &PointCount);
    Class::bindMethod(dec_Method("GetPoint",    "(int)->Vector3"),          &GetPoint);
    Class::bindMethod(dec_Method("SetPoint",    "(int,Vector3)->void"),     &SetPoint);
    Class::bindMethod(dec_Method("AddPoint",    "(Vector3)->void"),         &AddPoint);
    Class::bindMethod(dec_Method("RemovePoint", "(int)->void"),             &RemovePoint);
    Class::bindMethod(dec_Method("ClearPoints", "()->void"),                &ClearPoints);
    Class::bindMethod(dec_Method("SetLine",     "(Vector3,Vector3)->void"), &SetLine);
    Class::bindMethod(dec_Method("SetColor",    "(float,float,float,float)->void"), &SetColor);
    Class::bindMethod(dec_Method("SetEndColor", "(float,float,float,float)->void"), &SetEndColor);
    Class::bindMethod(dec_Method("SetTexture",  "(cstring)->void"),         &SetTexture);
    Class::bindMethod(dec_Method("SetUVScale",  "(float,float)->void"),     &SetUVScale);
    Class::bindMethod(dec_Method("SetUVOffset", "(float,float)->void"),     &SetUVOffset);
}

// CollisionInfo (what OnCollision* / OnTrigger* receive), PhysicsMaterial, Bounds
void Bind_PhysicsTypes() {
    using namespace PhysicsBindings;
    Class::bindClass<TDWorld::CollisionInfo>("CollisionInfo");
    Class::bindMethod(dec_Method("GetNode",             "()->Node3D"),  &InfoGetNode);
    Class::bindMethod(dec_Method("GetContactPoint",     "()->Vector3"), &InfoGetPoint);
    Class::bindMethod(dec_Method("GetContactNormal",    "()->Vector3"), &InfoGetNormal);
    Class::bindMethod(dec_Method("GetRelativeVelocity", "()->Vector3"), &InfoGetRelativeVelocity);
    Class::bindMethod(dec_Method("GetImpulse",          "()->float"),   &InfoGetImpulse);
    // PhysicsMaterial and Bounds are G# structs now (assets/api): see Runtime/StructCodec.h
}

void BindNativeClasses() {
    static bool done = false;
    if (done) return;
    done = true;
    Bind_Vector3();
    Bind_PhysicsTypes();   // CollisionInfo / PhysicsMaterial / Bounds: used by the node classes below
    Bind_Transform();
    Bind_NodeObject();
    Bind_Node3D();         // bases first: Class::bindBase<D, B> needs B registered
    Bind_Mesh3D();
    Bind_Collision3D();
    Bind_StaticBody3D();
    Bind_Cube3D();
    Bind_Capsule3D();
    Bind_Character3D();
    Bind_Camera3D();
    Bind_Light3D();
    Bind_Line3D();
}
