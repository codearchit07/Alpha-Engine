package AlphaEngine;
// A collidable node (a mesh that also has a collider shape and a physics body): Scene.CreateCollision(name), or a
// <Collision3D> | <StaticBody3D> | <Character3D> with a collider child (<BoxCollider3D>, <SphereCollider3D>,
// <CapsuleCollider3D>, <MeshCollider3D>) in World_Scene.xml. Collision is owned by the collider: there is no "Solid" flag;
// use SetEnabled(false) to switch a node's collision off.
public native class Collision3D : Mesh3D {
    public native bool HasCollider { get; }
    // the interpolated position the renderer draws (use it to follow a moving body visually)
    public native Vector3 RenderPosition { get; }

    public native void AddBox(Vector3 size);
    public native void AddSphere(float radius);
    public native void AddCapsule(float radius, float height);
    public native void RemoveCollider();

    // ── collider configuration ──────────────────────────────────────────────
    public native void SetEnabled(bool enabled);
    public native bool IsEnabled();
    // a trigger reports overlaps (OnTriggerEnter / Stay / Exit) and blocks nothing
    public native void SetIsTrigger(bool enabled);
    public native bool IsTrigger();
    // the collider's offset from the node's position
    public native void SetCenter(Vector3 center);
    public native Vector3 GetCenter();
    // layer 0..31, and a mask: bit i set = this collider interacts with layer i (default: all)
    public native void SetLayer(int layer);
    public native int GetLayer();
    public native void SetCollisionMask(int mask);
    public native int GetCollisionMask();
    public native void SetMaterial(PhysicsMaterial material);
    public native PhysicsMaterial GetMaterial();
    public native Bounds GetBounds();
    public native void SetFriction(float friction);
    public native float GetFriction();
    public native void SetBounciness(float bounciness);
    public native float GetBounciness();

    // ── rigidbody ───────────────────────────────────────────────────────────
    // The first AddForce / AddTorque / SetAngularVelocity makes the engine simulate this node: forces,
    // gravity, damping, then it bounces / slides against the world using the collider's material. Kinematic = a
    // script moves it, forces never do. On a Character3D these act on the Velocity the engine moves it by.
    public native void AddForce(Vector3 force);
    public native void AddForce(Vector3 force, ForceMode mode);
    public native void AddTorque(Vector3 torque);
    public native void AddTorque(Vector3 torque, ForceMode mode);
    public native void SetAngularVelocity(Vector3 velocity);
    public native Vector3 GetAngularVelocity();
    public native void SetMass(float mass);
    public native float GetMass();
    public native void SetGravityEnabled(bool enabled);
    public native void SetKinematic(bool enabled);
    // drops the forces / torques that were added but not yet applied
    public native void ClearForces();
    public native void SetLinearDamping(float damping);
    public native float GetLinearDamping();
    public native void SetAngularDamping(float damping);
    public native float GetAngularDamping();
}
