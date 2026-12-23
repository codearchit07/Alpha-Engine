package AlphaEngine;
// Surface properties of a collider: how it slides and bounces. A G# STRUCT (value type, no `new`):
//     PhysicsMaterial ice{0.05f, 0.0f};         // friction, bounciness
//   Friction    0 = ice ... 1 = rubber (a body slides less the higher it is)
//   Bounciness  0 = dead ... 1 = a perfect bounce
public struct PhysicsMaterial {
    public float Friction;
    public float Bounciness;
};
