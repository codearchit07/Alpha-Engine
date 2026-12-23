#pragma once
// =============================================================================
// Runtime/Vector3Bindings.h  -  SVec3: what scripts see as `Vector3` (a value type, copied by value).
// Declaration for the script compiler: assets/api/Vector3.gs.  Registration: Bind_Vector3() in Binding.cpp.
// =============================================================================
#include <cmath>
#include "math/Vectors.h"

struct SVec3 {
    float x = 0, y = 0, z = 0;
    SVec3() {}
    SVec3(float a, float b, float c) : x(a), y(b), z(c) {}
    SVec3(const TDWorld::Vector3& v) : x(v.x), y(v.y), z(v.z) {}
    operator TDWorld::Vector3() const { return TDWorld::Vector3(x, y, z); }
    SVec3 operator+(const SVec3& o) const { return SVec3(x + o.x, y + o.y, z + o.z); }
    SVec3 operator-(const SVec3& o) const { return SVec3(x - o.x, y - o.y, z - o.z); }
    SVec3 operator*(float s) const { return SVec3(x * s, y * s, z * s); }
    SVec3 operator/(float s) const { return SVec3(x / s, y / s, z / s); }
    bool  operator==(const SVec3& o) const { return x == o.x && y == o.y && z == o.z; }
    float length() const { return std::sqrt(x * x + y * y + z * z); }
    SVec3 normalize() const { float l = length(); return l > 0 ? SVec3(x / l, y / l, z / l) : SVec3(); }
    float dot(const SVec3& o) const { return x * o.x + y * o.y + z * o.z; }
    SVec3 cross(const SVec3& o) const { return SVec3(y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x); }
};
