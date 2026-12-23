package AlphaEngine;
// A 1 x 1 x 1 m cube centred on its position; the node's Scale sizes it (scale 50,1,50 = a 50 x 1 x 50 m slab).
// <Cube3D> in World_Scene.xml. Optional: alpha:color="r,g,b" (0..1). Add a <BoxCollider3D/> child to make it collide
// (collision comes only from colliders). It is a Node3D through Collision3D, so it draws and can carry scripts.
public native class Cube3D : Collision3D {
}
