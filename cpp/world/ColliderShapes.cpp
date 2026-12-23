// =============================================================================
// world/ColliderShapes.cpp  -  a collider's shape in WORLD space (one answer for the shot query and the debug wireframe)
// A collider on a bone (the head sphere on 'Head', the body capsule on 'Spine2') follows that bone through the node's attach matrix;
// every other collider sits at its node's world position. Shared state: WorldInternal.h, public API: ColliderWorld there.
// =============================================================================
#include "world/WorldInternal.h"
#include <cmath>

namespace TDWorld {

static Vector3 xform(const float* M, const Vector3& p) {
    return Vector3(M[0]*p.x + M[4]*p.y + M[8]*p.z  + M[12],
                   M[1]*p.x + M[5]*p.y + M[9]*p.z  + M[13],
                   M[2]*p.x + M[6]*p.y + M[10]*p.z + M[14]);
}
static float axisLen(const float* M, int col) { return sqrtf(M[col*4]*M[col*4] + M[col*4+1]*M[col*4+1] + M[col*4+2]*M[col*4+2]); }

bool colliderWorld(const Node3D* n, bool interpolated, float alpha, ColliderWorld& out) {
    const Collision3D* cn = as<Collision3D>(n);
    if (!cn || !cn->hasCollider) return false;
    const Collider& c = cn->collider;
    out.shape = c.shape;

    if (onBone(n)) {                                             // follows a bone: the attach matrix carries position, rotation and scale
        float M[16];
        if (!nodeAttachMatrix(n, interpolated, alpha, M)) return false;      // the parent / bone does not exist (yet)
        const float s = (axisLen(M, 0) + axisLen(M, 1) + axisLen(M, 2)) / 3.f;
        out.radius = c.radius * s;
        switch (c.shape) {
        case ColliderShape::Sphere: out.a = xform(M, c.center); break;
        case ColliderShape::Capsule: {
            float hh = c.height * 0.5f - c.radius; if (hh < 0.f) hh = 0.f;
            const Vector3 ax = c.direction == 0 ? Vector3::Right() : c.direction == 2 ? Vector3::Back() : Vector3::Up();
            out.a = xform(M, c.center - ax * hh); out.b = xform(M, c.center + ax * hh);
            break;
        }
        default: {                                               // Box: the AABB of its eight transformed corners
            const Vector3 h = Vector3::Scale(c.size, Vector3::One()) * 0.5f;
            Vector3 mn(1e30f, 1e30f, 1e30f), mx(-1e30f, -1e30f, -1e30f);
            for (int i = 0; i < 8; i++) {
                const Vector3 p = xform(M, c.center + Vector3((i & 1) ? h.x : -h.x, (i & 2) ? h.y : -h.y, (i & 4) ? h.z : -h.z));
                mn = Vector3(fminf(mn.x, p.x), fminf(mn.y, p.y), fminf(mn.z, p.z));
                mx = Vector3(fmaxf(mx.x, p.x), fmaxf(mx.y, p.y), fmaxf(mx.z, p.z));
            }
            out.boxMin = mn; out.boxMax = mx;
        }
        }
        return true;
    }

    Collider t = c;                                              // on its node: the same numbers the physics reads
    t.worldPos   = interpolated ? renderWorldPos(const_cast<Node3D*>(n), alpha) : n->GetWorldPosition3D();
    t.worldScale = Vector3(n->transform.scale.x, n->transform.scale.y, n->transform.scale.z);
    out.radius = t.radius;
    switch (c.shape) {
    case ColliderShape::Sphere:  out.a = t.worldPos + t.center; break;
    case ColliderShape::Capsule: t.GetCapsulePoints(out.a, out.b); break;
    default: { const Bounds b = t.GetBounds(); out.boxMin = b.Min(); out.boxMax = b.Max(); }   // Box, and Mesh (bounds only: the triangles are drawn from the world-triangle cache)
    }
    return true;
}

}  // namespace TDWorld
