#pragma once
// =============================================================================
// scripts/ScriptUtils.h  —  Shared inline utilities for all script classes
// =============================================================================
// Centralises helpers that were copy-pasted across the native scripts:
//   • normalizeAngle   — wrap angle delta into (-180, 180]
//   • yawToward        — compute yaw needed to face a direction
//   • smoothRotateY    — lerp transform->rotation.y toward a target yaw
//   • syncToNode       — no-op for a script's own transform (it IS node->transform)
//   • syncFromNode     — same; only copies for a foreign scratch Transform
//   • cameraForwardDir — compute normalised camera look direction
// =============================================================================

#include "world/World.h"
#include "nodes/Transform.h"
#include <math.h>

struct Node3D;

namespace ScriptUtils {

static constexpr float kPi = 3.14159265f;
static constexpr float kRad2Deg = 180.f / kPi;

// Wraps an angle delta so it stays in (-180, 180].
inline float normalizeAngle(float d) {
    while (d >  180.f) d -= 360.f;
    while (d < -180.f) d += 360.f;
    return d;
}

// Returns the yaw (degrees) needed to face the direction (vx, vz).
inline float yawToward(float vx, float vz) {
    return atan2f(vx, vz) * kRad2Deg;
}

// Smoothly rotates transform->rotation.y toward targetYaw by at most maxStep
// degrees per call.  Pass maxStep=1e6f for an instant snap.
inline void smoothRotateY(TDWorld::Transform* t, float targetYaw, float stepDeg) {
    if (!t) return;
    float diff = normalizeAngle(targetYaw - t->rotation.y);
    float step = (fabsf(diff) < stepDeg) ? diff : stepDeg * (diff > 0.f ? 1.f : -1.f);
    t->rotation.y += step;
}

// Lerps transform->rotation.y toward targetYaw (Unity-style smooth turn).
inline void lerpRotateY(TDWorld::Transform* t, float targetYaw, float alpha) {
    if (!t) return;
    float diff = normalizeAngle(targetYaw - t->rotation.y);
    t->rotation.y += diff * alpha;
}

// Native scripts' `transform` IS node->transform (ScriptSystem::Attach points it there),
// so there is nothing to copy. These two stay as safe no-ops for a caller that holds a
// DIFFERENT Transform (a scratch copy): they then copy position + yaw only — characters
// don't tilt, so a full SetTransform() would stomp rotation.x/z needlessly.
inline void syncToNode(Node3D* node, const TDWorld::Transform* t) {
    if (!node || !t || t == &node->transform) return;
    node->transform.position   = t->position;
    node->transform.rotation.y = t->rotation.y;
}
inline void syncFromNode(TDWorld::Transform* t, const Node3D* node) {
    if (!t || !node || t == &node->transform) return;
    t->position   = node->transform.position;
    t->rotation.y = node->transform.rotation.y;
}

// Returns the normalised camera look direction from yaw + pitch.
// Returns Vector3::Zero() on a degenerate camera.
inline TDWorld::Vector3 cameraForwardDir(float yaw, float pitch) {
    float x =  sinf(yaw) * cosf(pitch);
    float y = -sinf(pitch);
    float z = -cosf(yaw) * cosf(pitch);
    float len = sqrtf(x*x + y*y + z*z);
    if (len < 1e-6f) return TDWorld::Vector3::Zero();
    return TDWorld::Vector3(x / len, y / len, z / len);
}

// Returns the camera eye + look direction for the currently active camera.
// Returns false if no camera is available.
inline bool getCameraRay(float& ex, float& ey, float& ez,
                         TDWorld::Vector3& dir) {
    Camera* cam = TDWorld::getActiveCamera();
    if (!cam) return false;
    TDWorld::getCameraEye(ex, ey, ez);
    dir = cameraForwardDir(cam->yaw, cam->pitch);
    return dir.SqrMagnitude() > 1e-10f;
}

} // namespace ScriptUtils
