#pragma once
// math/Geometry.h  —  plain geometry data shared by render/, loaders/ and world/ (ENGINE_CONTRACT.md, module Math).
// Moved out of world/Collider.h so render/ and loaders/ do not depend on world/. Layout is unchanged.
#include "math/Vectors.h"
namespace TDWorld {
struct ColTri { Vector3 a, b, c; };   // world-space collision triangle
}
