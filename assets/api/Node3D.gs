package AlphaEngine;
// The basic node: identity, activity, Transform, hierarchy, scripts. No mesh, collider, team or health:
// those are Mesh3D / Collision3D / Character3D, and what a node DOES is decided by its scripts.
public native class Node3D {
    public native int Id { get; }
    public native string Name { get; set; }
    // false = hidden, collider off, scripts paused; true restores it
    public native bool Active { get; set; }
    public native Transform Transform { get; }
    // the struct this node really is: "Node3D", "Mesh3D", "Collision3D", "StaticBody3D", "Character3D", "Camera3D", "Light3D"
    public native string TypeName { get; }

    // ── hierarchy: Transform.Position / Rotation are LOCAL to the parent (world values when there is none) ──
    public native Node3D Parent();
    // make this node a child of `parent` (null = a root node again). The local values are kept as they are.
    public native void SetParent(Node3D parent);
    // false = follows the parent's POSITION only; the node's rotation stays its own (a camera that looks where the
    // player aims, not where the player body faces). Default true.
    public native bool InheritRotation { get; set; }
    // the node's place in the world (setting converts to local values for the current parent)
    public native Vector3 WorldPosition { get; set; }
    // m/s, world space. Assign it directly (node.Velocity = Vector3{...}); the engine integrates it every fixed step: a Character3D is moved with
    // sliding and gravity (write only x / z and keep y: Velocity = Vector3{vx, Velocity.Y, vz}), a rigid body is simulated, any other node moves by Velocity * dt.
    public native Vector3 Velocity { get; set; }
    public native Vector3 WorldRotation { get; set; }
    public native int ChildCount();
    public native Node3D Child(int index);

    public native bool AddScript(cstring file);
    public native int SendMessage(cstring method);

    // GetComponent<T>() / GetComponents<T>(): a script class or a native class. `[TypeArgs]` passes the type's name as
    // the trailing string, which is what the native side reads.   Character3D c = node.GetComponent<Character3D>();
    [TypeArgs] public native T GetComponent<T>(cstring type);
    [TypeArgs] public native T[] GetComponents<T>(cstring type);
    // AttachComponent<T>() is declared on NodeObject (the root); the compiler does not find a generic native method through a derived
    // class, so it is repeated here. One binding serves both (ScriptBindings.cpp, class "NodeObject").
    [TypeArgs] public native T AttachComponent<T>(cstring type);
}
