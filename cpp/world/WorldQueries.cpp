// =============================================================================
// world/WorldQueries.cpp  -  Collider components, raycasts / casts / overlap checks, sphere-vs-mesh push-out
// (split out of the old world/*.cpp; shared state: WorldInternal.h, public API: World.h)
// =============================================================================
#include "world/WorldInternal.h"

namespace TDWorld {

// =============================================================================
// Collider API
// =============================================================================
void addBoxCollider(Node3D* n, const Vector3& size) {
    if (!n) return;
    must<Collision3D>(n).collider.shape=ColliderShape::Box; must<Collision3D>(n).collider.size=size;
    must<Collision3D>(n).collider.worldPos=Vector3(n->transform.position.x,n->transform.position.y,n->transform.position.z);
    must<Collision3D>(n).hasCollider = true; GetCollisionWorld().Register(&must<Collision3D>(n).collider);
}
void addSphereCollider(Node3D* n, float radius) {
    if (!n) return;
    must<Collision3D>(n).collider.shape=ColliderShape::Sphere; must<Collision3D>(n).collider.radius=radius;
    must<Collision3D>(n).collider.worldPos=Vector3(n->transform.position.x,n->transform.position.y,n->transform.position.z);
    must<Collision3D>(n).hasCollider = true; GetCollisionWorld().Register(&must<Collision3D>(n).collider);
}
void addCapsuleCollider(Node3D* n, float radius, float height) {
    if (!n) return;
    must<Collision3D>(n).collider.shape=ColliderShape::Capsule;
    must<Collision3D>(n).collider.radius=radius; must<Collision3D>(n).collider.height=height;
    must<Collision3D>(n).collider.worldPos=Vector3(n->transform.position.x,n->transform.position.y,n->transform.position.z);
    must<Collision3D>(n).hasCollider = true; GetCollisionWorld().Register(&must<Collision3D>(n).collider);
}
void removeCollider(Node3D* n) {
    if (!n) return; GetCollisionWorld().Unregister(&must<Collision3D>(n).collider); must<Collision3D>(n).hasCollider = false;
}

// Physics cast wrappers
bool Raycast(const Vector3& o,const Vector3& d,float dist,RaycastHit& h)
    {return GetCollisionWorld().Raycast(o,d,dist,h);}
bool SphereCast(const Vector3& o,float r,const Vector3& d,float dist,RaycastHit& h)
    {return GetCollisionWorld().SphereCast(o,r,d,dist,h);}
bool CapsuleCast(const Vector3& p0,const Vector3& p1,float r,const Vector3& d,float dist,RaycastHit& h)
    {return GetCollisionWorld().CapsuleCast(p0,p1,r,d,dist,h);}
bool BoxCast(const Vector3& o,const Vector3& half,const Vector3& d,float dist,RaycastHit& h)
    {return GetCollisionWorld().BoxCast(o,half,d,dist,h);}
bool LineCast(const Vector3& s,const Vector3& e,RaycastHit& h)
    {return GetCollisionWorld().LineCast(s,e,h);}
bool CheckSphere(const Vector3& c,float r)       {return GetCollisionWorld().CheckSphere(c,r);}
bool CheckCapsule(const Vector3& p0,const Vector3& p1,float r){return GetCollisionWorld().CheckCapsule(p0,p1,r);}
bool CheckBox(const Vector3& c,const Vector3& half){return GetCollisionWorld().CheckBox(c,half);}
int  OverlapSphere(const Vector3& c,float r,Collider** res,int max)
    {return GetCollisionWorld().OverlapSphere(c,r,res,max);}

// =============================================================================
// resolveSphereMesh — public; used by CameraScript
// =============================================================================
bool resolveSphereMesh(float& x, float& y, float& z, float radius, Vector3* outNormal,
                       float capsuleHeight)
{
    // Build a proper capsule from the given sphere centre + height.
    // PlayerScript passes y = pos + radius (bottom sphere centre), so:
    //   capsule base = y - radius  (feet)
    //   capsule height = capsuleHeight (full body, default = radius*2 if not given)
    static Character3D scratch;          // a capsule to resolve against the world (never registered as a node)
    scratch.hasCollider = false;
    scratch.transform.position.x = x;
    scratch.transform.position.y = y - radius;    // feet
    scratch.transform.position.z = z;
    scratch.radius = radius;
    scratch.height = (capsuleHeight > radius * 2.f) ? capsuleHeight : radius * 2.f;

    Vector3 hitN;
    bool any = resolveCollisions(&scratch, &hitN);
    x = scratch.transform.position.x;
    y = scratch.transform.position.y + radius;
    z = scratch.transform.position.z;
    if (outNormal) *outNormal = hitN;
    return any;
}
}  // namespace TDWorld

