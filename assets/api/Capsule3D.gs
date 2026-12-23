package AlphaEngine;
// A 2 m tall, 0.5 m radius capsule (axis Y) centred on its position; the node's Scale sizes it.
// <Capsule3D alpha:color="r,g,b"> in World_Scene.xml. Optional: alpha:attachTo="Player" alpha:attachBone="mixamorig:RightHand"
// makes it follow a node (and one of its bones). A Node3D through Collision3D: it draws and can carry scripts.
public native class Capsule3D : Collision3D {
}
