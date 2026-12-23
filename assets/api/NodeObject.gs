package AlphaEngine;
// The root of everything a scene is made of (Unity's GameObject): a Node3D in the 3D world and a View in the UI tree
// both ARE a NodeObject. It carries only what every one of them has: a name, an on/off switch and the real type.
public native class NodeObject {
    public native string Name { get; set; }
    // false = switched off: a Node3D is hidden, its collider is off and its scripts are paused; a View is hidden.
    public native bool Active { get; set; }
    // the struct this object really is: "Node3D", "Mesh3D", "Character3D", "Camera3D", "View" ...
    public native string TypeName { get; }
    // AttachComponent<T>(): add a script class at runtime (Unity AddComponent<T>()); returns the new instance, null if T is not a script class.
    // Every script lives in a component of its own, an object can have many.     Health h = node.AttachComponent<Health>();
    [TypeArgs] public native T AttachComponent<T>(cstring type);
    // GetComponent<T>() / GetComponents<T>(): a script class (this object's own first, then the scene's) or a native component type.
    // On a view only script classes and Camera3D can be found (a view has no 3D node).   Health h = other.GetComponent<Health>();
    [TypeArgs] public native T GetComponent<T>(cstring type);
    [TypeArgs] public native T[] GetComponents<T>(cstring type);
}
