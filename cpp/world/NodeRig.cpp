#include "world/NodeRig.h"
#include "world/World.h"
#include "animation/AnimationData.h"

namespace TDWorld {
// Same guards as the old AnimData::applyToNode: a non-null Mesh3D that owns an animator.
void applyRigToNode(Node3D* n, const char* rigName) {
    if (!n) return;
    Mesh3D* nm = as<Mesh3D>(n);
    if (!nm || !nm->animator) return;
    AnimData::applyToMesh(meshIndexOf(n), nm->animator, rigName, n->name);
}
}
