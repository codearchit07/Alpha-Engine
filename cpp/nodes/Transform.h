#pragma once
// =============================================================================
// nodes/Transform.h  —  Unity-style Transform for Node3D objects  (TDWorld)
// =============================================================================
// Node3D owns exactly one Transform (Node3D::transform). Scripts' `transform` pointer
// aims at that same object — there are no raw pos/rot/scale arrays and no sync step.
// Usage:
//   node->transform.position.x = 5.f;   // Node3D::transform is the ONE copy
//   node->transform.rotation.y += 90.f;        // degrees
//   Vector3 wp = node->transform.GetWorldPosition();
//   node->transform.Translate(Vector3(0,0,1));
//   node->transform.LookAt(target->transform.position);
// =============================================================================

#include "math/Vectors.h"
#include <math.h>

namespace TDWorld {

// ─────────────────────────────────────────────────────────────────────────────
// Transform
// ─────────────────────────────────────────────────────────────────────────────
struct Transform {
    // ── Local-space values ────────────────────────────────────────────────────
    Vector3 position = Vector3::Zero();
    Vector3 rotation = Vector3::Zero();   // Euler degrees (X=pitch Y=yaw Z=roll)
    Vector3 scale    = Vector3::One();

    // ── Hierarchy ─────────────────────────────────────────────────────────────
    Transform* parent   = nullptr;
    // (children tracked externally by SceneGraph — not stored here to avoid
    //  dynamic allocation inside the fixed-size Node3D array)

    // ── World-space getters ───────────────────────────────────────────────────
    Vector3 GetWorldPosition() const {
        // STRICT GUARD: parent hierarchy is NEVER used in TDWorld scripts.
        // parent must always be nullptr. If it is non-null, something corrupted
        // it — return local position immediately (never follow the pointer).
        if (!parent) return position;
        // Safety: if parent is somehow set, return local only — never recurse.
        return position;
    }
    Vector3 GetWorldRotation() const {
        if (!parent) return rotation;
        return rotation;
    }
    Vector3 GetWorldScale() const {
        if (!parent) return scale;
        return scale;
    }

    // ── World-space setters ───────────────────────────────────────────────────
    void SetWorldPosition(const Vector3& wp) {
        // No hierarchy in this engine — world == local.
        position = wp;
    }
    void SetWorldRotation(const Vector3& wr) {
        rotation = wr;
    }

    // ── Directional helpers (derived from Y-axis yaw rotation) ───────────────
    Vector3 Forward() const {
        float yaw = rotation.y * (3.14159265f / 180.f);
        return Vector3(sinf(yaw), 0.f, -cosf(yaw)).Normalised();
    }
    Vector3 Right() const {
        float yaw = rotation.y * (3.14159265f / 180.f);
        return Vector3(cosf(yaw), 0.f, sinf(yaw)).Normalised();
    }
    Vector3 Up() const {
        return Vector3::Up();    // simplified: no roll/pitch for Up
    }

    // ── Translate (world-space offset) ───────────────────────────────────────
    void Translate(const Vector3& delta) {
        position = position + delta;
    }

    // ── Rotate (add Euler degrees) ────────────────────────────────────────────
    void Rotate(float dx, float dy, float dz) {
        rotation.x += dx;
        rotation.y += dy;
        rotation.z += dz;
        _wrapAngles();
    }
    void Rotate(const Vector3& euler) { Rotate(euler.x, euler.y, euler.z); }

    // ── LookAt (point Y-rotation toward target, optionally tilt X) ───────────
    void LookAt(const Vector3& target, bool includePitch = false) {
        // Use local position directly — hierarchy not used in this engine.
        Vector3 dir = (target - position).Normalised();
        rotation.y = atan2f(dir.x, -dir.z) * (180.f / 3.14159265f);
        if (includePitch) {
            float dist = sqrtf(dir.x*dir.x + dir.z*dir.z);
            rotation.x = -atan2f(dir.y, dist) * (180.f / 3.14159265f);
        }
    }

    // ── Lerp (for smooth movement in scripts) ─────────────────────────────────
    static Transform Lerp(const Transform& a, const Transform& b, float t) {
        Transform out;
        out.position = Vector3::Lerp(a.position, b.position, t);
        out.scale    = Vector3::Lerp(a.scale,    b.scale,    t);
        // Shortest-path per-component rotation lerp
        for (int i = 0; i < 3; i++) {
            float diff = (&b.rotation.x)[i] - (&a.rotation.x)[i];
            while (diff >  180.f) diff -= 360.f;
            while (diff < -180.f) diff += 360.f;
            (&out.rotation.x)[i] = (&a.rotation.x)[i] + diff * t;
        }
        return out;
    }

private:
    void _wrapAngles() {
        auto w = [](float& a){
            while (a >  180.f) a -= 360.f;
            while (a < -180.f) a += 360.f;
        };
        w(rotation.x); w(rotation.y); w(rotation.z);
    }
};

} // namespace TDWorld
