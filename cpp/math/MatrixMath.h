#pragma once

void matIdentity(float* m);
void matMul(float* out, const float* a, const float* b);
void matPerspective(float* m, float fov, float aspect, float znear, float zfar);
void matTranslate(float* m, float x, float y, float z);
void matRotateX(float* m, float angle);
void matRotateY(float* m, float angle);
void matRotateZ(float* m, float angle);
void matRotateYX(float* m, float yaw, float pitch);
// Eye looks at target, worldUp = (0,1,0). Column-major output.
void matLookAt(float* V, float ex, float ey, float ez,
                          float tx, float ty, float tz);
// Symmetric orthographic projection (column-major, GL convention).
void matOrtho(float* m, float l, float r, float b, float t, float n, float f);
// Model matrix: Y-axis rotation + translation (no scale). Column-major.
void matModel(float* m, float x, float y, float z, float ry);
void matScale3(float* m, float x, float y, float z);
