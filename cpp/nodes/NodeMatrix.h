#pragma once
// nodes/NodeMatrix.h -- model matrix of a node (pure math on its Transform), usable by render/ and world/ alike.
// Moved out of world/NodeHierarchy.cpp (same body, same namespace) so render/StaticBatching.cpp needs no world/ include.
#include "nodes/Nodes.h"
namespace TDWorld {
// Model matrix (column-major) of a node: T(wp) * Ry(yaw) * Rx(rot.x) * Rz(rot.z) * S(scale). Rotation is the FULL Euler
// rotation of the node's Transform (it used to be yaw only, so rotation x / z in the scene file did nothing).
void nodeModelMatrix(const Node3D* n, const Vector3& wp, float yawDeg, float* M16);
}
