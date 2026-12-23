// extension/graphics/scene/SceneMath.h — small CPU math for scene preparation (Stage 7). Standard library only, no globals.
// Frustum extraction, the sphere test and the node model matrix reproduce the legacy code bit for bit in structure
// (render/FrustumCulling.cpp, nodes/NodeMatrix.cpp); tests compare them with the legacy functions.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include "extension/graphics/FiniteBits.h"

namespace gfx { namespace scene {

struct Plane { float x = 0, y = 0, z = 0, d = 0; };
struct Frustum { Plane p[6]; };

// True when every float is finite (the test itself lives in the core: extension/graphics/FiniteBits.h; scene/ may depend on the core helper, never the reverse).
inline bool allFinite(const float* f, size_t n) { return gfx::allFiniteBits(f, n); }

// vp: column-major view-projection matrix (as the legacy API_extractFrustum).
inline Frustum extractFrustum(const float* vp) {
    Frustum f;
    f.p[0] = {vp[3] + vp[0], vp[7] + vp[4], vp[11] + vp[8],  vp[15] + vp[12]};   // left
    f.p[1] = {vp[3] - vp[0], vp[7] - vp[4], vp[11] - vp[8],  vp[15] - vp[12]};   // right
    f.p[2] = {vp[3] + vp[1], vp[7] + vp[5], vp[11] + vp[9],  vp[15] + vp[13]};   // bottom
    f.p[3] = {vp[3] - vp[1], vp[7] - vp[5], vp[11] - vp[9],  vp[15] - vp[13]};   // top
    f.p[4] = {vp[3] + vp[2], vp[7] + vp[6], vp[11] + vp[10], vp[15] + vp[14]};   // near
    f.p[5] = {vp[3] - vp[2], vp[7] - vp[6], vp[11] - vp[10], vp[15] - vp[14]};   // far
    for (int i = 0; i < 6; ++i) {
        const float len = std::sqrt(f.p[i].x * f.p[i].x + f.p[i].y * f.p[i].y + f.p[i].z * f.p[i].z);
        if (len > 1e-6f) { f.p[i].x /= len; f.p[i].y /= len; f.p[i].z /= len; f.p[i].d /= len; }
    }
    return f;
}
inline bool sphereInFrustum(const Frustum& f, float cx, float cy, float cz, float r) {
    for (int i = 0; i < 6; ++i) if (f.p[i].x * cx + f.p[i].y * cy + f.p[i].z * cz + f.p[i].d < -r) return false;
    return true;
}

// Column-major 4x4 helpers (same conventions as math/MatrixMath.cpp).
inline void matIdentity(float* m) { std::memset(m, 0, 64); m[0] = m[5] = m[10] = m[15] = 1.f; }
inline void matMul(float* o, const float* a, const float* b) {
    float r[16];
    for (int c = 0; c < 4; ++c) for (int r0 = 0; r0 < 4; ++r0)
        r[c * 4 + r0] = a[r0] * b[c * 4] + a[4 + r0] * b[c * 4 + 1] + a[8 + r0] * b[c * 4 + 2] + a[12 + r0] * b[c * 4 + 3];
    std::memcpy(o, r, 64);
}
// Model matrix of a scene proxy: T(pos) * Ry(yaw) * Rx(rotX) * Rz(rotZ) * S(scale); angles in degrees (legacy nodeModelMatrix).
inline void modelMatrix(const float pos[3], float yawDeg, float rotXDeg, float rotZDeg, const float scale[3], float* M) {
    const float D2R = 3.14159265f / 180.f;
    float T[16], Ry[16], Rx[16], Rz[16], S[16], a[16], b[16], c[16];
    matIdentity(T); T[12] = pos[0]; T[13] = pos[1]; T[14] = pos[2];
    const float y = yawDeg * D2R, x = rotXDeg * D2R, z = rotZDeg * D2R;
    matIdentity(Ry); Ry[0] = std::cos(y); Ry[2] = -std::sin(y); Ry[8] = std::sin(y); Ry[10] = std::cos(y);
    matIdentity(Rx); Rx[5] = std::cos(x); Rx[6] = std::sin(x); Rx[9] = -std::sin(x); Rx[10] = std::cos(x);
    matIdentity(Rz); Rz[0] = std::cos(z); Rz[1] = std::sin(z); Rz[4] = -std::sin(z); Rz[5] = std::cos(z);
    matIdentity(S); S[0] = scale[0]; S[5] = scale[1]; S[10] = scale[2];
    matMul(a, T, Ry); matMul(b, a, Rx); matMul(c, b, Rz); matMul(M, c, S);
}

}}  // namespace gfx::scene
