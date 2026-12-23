#include "nodes/NodeMatrix.h"
#include "math/MatrixMath.h"

namespace TDWorld {

void nodeModelMatrix(const Node3D* n, const Vector3& wp, float yawDeg, float* M) {
    const float D2R = 3.14159265f / 180.f;
    float T[16], Ry[16], Rx[16], Rz[16], S[16], a[16], b[16], c[16];
    matTranslate(T, wp.x, wp.y, wp.z);
    matRotateY(Ry, yawDeg * D2R); matRotateX(Rx, n->transform.rotation.x * D2R); matRotateZ(Rz, n->transform.rotation.z * D2R);
    matScale3(S, n->transform.scale.x, n->transform.scale.y, n->transform.scale.z);
    matMul(a, T, Ry); matMul(b, a, Rx); matMul(c, b, Rz); matMul(M, c, S);
}

} // namespace TDWorld
