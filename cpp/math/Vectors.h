#pragma once
// =============================================================================
// math/Vectors.h  —  Vector2 / Vector3 / Vector4 Math Library  (TDWorld)
// =============================================================================
// All types are float-precision.  Every function is inline so no .cpp linkage
// is needed for external callers; math/Vectors.cpp provides the non-inline helpers
// (Slerp, OrthoNormalBasis, etc.) that are heavier.
// =============================================================================

#include <math.h>

namespace TDWorld {

// ─────────────────────────────────────────────────────────────────────────────
// Vector2
// ─────────────────────────────────────────────────────────────────────────────
struct Vector2 {
    float x, y;

    Vector2()                    : x(0),  y(0)  {}
    Vector2(float x, float y)    : x(x),  y(y)  {}

    // Constants
    static Vector2 Zero()  { return {0, 0}; }
    static Vector2 One()   { return {1, 1}; }
    static Vector2 Up()    { return {0, 1}; }
    static Vector2 Right() { return {1, 0}; }

    // Arithmetic operators
    Vector2 operator+(const Vector2& o) const { return {x+o.x, y+o.y}; }
    Vector2 operator-(const Vector2& o) const { return {x-o.x, y-o.y}; }
    Vector2 operator*(float s)          const { return {x*s,   y*s};   }
    Vector2 operator/(float s)          const { return {x/s,   y/s};   }
    Vector2& operator+=(const Vector2& o)     { x+=o.x; y+=o.y; return *this; }
    Vector2& operator-=(const Vector2& o)     { x-=o.x; y-=o.y; return *this; }
    Vector2& operator*=(float s)              { x*=s;   y*=s;   return *this; }
    Vector2& operator/=(float s)              { x/=s;   y/=s;   return *this; }
    Vector2  operator-()                const { return {-x, -y}; }
    bool     operator==(const Vector2& o) const { return x==o.x && y==o.y; }
    bool     operator!=(const Vector2& o) const { return !(*this==o); }

    // Magnitude
    float SqrMagnitude() const { return x*x + y*y; }
    float Magnitude()    const { return sqrtf(SqrMagnitude()); }

    // Normalise (returns zero vector if near-degenerate)
    Vector2 Normalised() const {
        float l = Magnitude();
        return (l > 1e-6f) ? Vector2(x/l, y/l) : Vector2::Zero();
    }
    void Normalise() { *this = Normalised(); }

    // Dot product
    static float Dot(const Vector2& a, const Vector2& b) {
        return a.x*b.x + a.y*b.y;
    }

    // Perpendicular (rotate 90° CCW)
    Vector2 Perpendicular() const { return {-y, x}; }

    // Angle between two vectors (degrees)
    static float Angle(const Vector2& a, const Vector2& b) {
        float d   = Dot(a.Normalised(), b.Normalised());
        d = (d < -1.f) ? -1.f : (d > 1.f ? 1.f : d);
        return acosf(d) * (180.f / 3.14159265f);
    }

    // Lerp
    static Vector2 Lerp(const Vector2& a, const Vector2& b, float t) {
        return a + (b - a) * t;
    }

    // Distance
    static float Distance(const Vector2& a, const Vector2& b) {
        return (b - a).Magnitude();
    }

    // Reflect v around normal n  (n must be unit)
    static Vector2 Reflect(const Vector2& v, const Vector2& n) {
        return v - n * (2.f * Dot(v, n));
    }

    // Component-wise min / max
    static Vector2 Min(const Vector2& a, const Vector2& b) {
        return { a.x<b.x?a.x:b.x,  a.y<b.y?a.y:b.y };
    }
    static Vector2 Max(const Vector2& a, const Vector2& b) {
        return { a.x>b.x?a.x:b.x,  a.y>b.y?a.y:b.y };
    }

    // Scale component-wise
    static Vector2 Scale(const Vector2& a, const Vector2& b) {
        return { a.x*b.x, a.y*b.y };
    }

    // Clamp magnitude
    Vector2 ClampMagnitude(float maxLen) const {
        float sq = SqrMagnitude();
        if (sq > maxLen*maxLen) return Normalised() * maxLen;
        return *this;
    }

    float* Ptr() { return &x; }
    const float* Ptr() const { return &x; }
};

inline Vector2 operator*(float s, const Vector2& v) { return v * s; }


// ─────────────────────────────────────────────────────────────────────────────
// Vector3
// ─────────────────────────────────────────────────────────────────────────────
struct Vector3 {
    float x, y, z;

    Vector3()                         : x(0),  y(0),  z(0)  {}
    Vector3(float x, float y, float z): x(x),  y(y),  z(z)  {}
    // Construct from float array
    explicit Vector3(const float* p)  : x(p[0]), y(p[1]), z(p[2]) {}

    // Constants
    static Vector3 Zero()    { return {0, 0, 0}; }
    static Vector3 One()     { return {1, 1, 1}; }
    static Vector3 Up()      { return {0, 1, 0}; }
    static Vector3 Down()    { return {0,-1, 0}; }
    static Vector3 Forward() { return {0, 0,-1}; }
    static Vector3 Back()    { return {0, 0, 1}; }
    static Vector3 Right()   { return {1, 0, 0}; }
    static Vector3 Left()    { return {-1,0, 0}; }

    // Arithmetic
    Vector3 operator+(const Vector3& o) const { return {x+o.x, y+o.y, z+o.z}; }
    Vector3 operator-(const Vector3& o) const { return {x-o.x, y-o.y, z-o.z}; }
    Vector3 operator*(float s)          const { return {x*s,   y*s,   z*s};   }
    Vector3 operator/(float s)          const { return {x/s,   y/s,   z/s};   }
    Vector3& operator+=(const Vector3& o)     { x+=o.x; y+=o.y; z+=o.z; return *this; }
    Vector3& operator-=(const Vector3& o)     { x-=o.x; y-=o.y; z-=o.z; return *this; }
    Vector3& operator*=(float s)              { x*=s;   y*=s;   z*=s;   return *this; }
    Vector3& operator/=(float s)              { x/=s;   y/=s;   z/=s;   return *this; }
    Vector3  operator-()                const { return {-x, -y, -z}; }
    bool     operator==(const Vector3& o) const { return x==o.x && y==o.y && z==o.z; }
    bool     operator!=(const Vector3& o) const { return !(*this==o); }

    // Magnitude
    float SqrMagnitude() const { return x*x + y*y + z*z; }
    float Magnitude()    const { return sqrtf(SqrMagnitude()); }

    // Normalise
    Vector3 Normalised() const {
        float l = Magnitude();
        return (l > 1e-6f) ? Vector3(x/l, y/l, z/l) : Vector3::Up();
    }
    void Normalise() { *this = Normalised(); }

    // --- Static math ops ---

    // Dot product
    static float Dot(const Vector3& a, const Vector3& b) {
        return a.x*b.x + a.y*b.y + a.z*b.z;
    }

    // Cross product  (a × b)
    static Vector3 Cross(const Vector3& a, const Vector3& b) {
        return {
            a.y*b.z - a.z*b.y,
            a.z*b.x - a.x*b.z,
            a.x*b.y - a.y*b.x
        };
    }

    // Angle between two vectors (degrees, 0–180)
    static float Angle(const Vector3& a, const Vector3& b) {
        float d = Dot(a.Normalised(), b.Normalised());
        d = (d < -1.f) ? -1.f : (d > 1.f ? 1.f : d);
        return acosf(d) * (180.f / 3.14159265f);
    }

    // Signed angle around an axis (degrees)
    static float SignedAngle(const Vector3& from, const Vector3& to, const Vector3& axis) {
        float angle = Angle(from, to);
        Vector3 cross = Cross(from, to);
        if (Dot(axis, cross) < 0.f) angle = -angle;
        return angle;
    }

    // Linear interpolation
    static Vector3 Lerp(const Vector3& a, const Vector3& b, float t) {
        return a + (b - a) * t;
    }

    // Distance
    static float Distance(const Vector3& a, const Vector3& b) {
        return (b - a).Magnitude();
    }

    // Reflect v around normal n  (n must be unit)
    static Vector3 Reflect(const Vector3& v, const Vector3& n) {
        return v - n * (2.f * Dot(v, n));
    }

    // Project v onto direction  (direction not required to be unit)
    static Vector3 Project(const Vector3& v, const Vector3& dir) {
        float len2 = dir.SqrMagnitude();
        if (len2 < 1e-12f) return Zero();
        return dir * (Dot(v, dir) / len2);
    }

    // Project onto plane (normal must be unit)
    static Vector3 ProjectOnPlane(const Vector3& v, const Vector3& normal) {
        return v - normal * Dot(v, normal);
    }

    // Project AND preserve original magnitude  (used in CollideAndSlide)
    static Vector3 ProjectAndScale(const Vector3& vec, const Vector3& normal) {
        float mag  = vec.Magnitude();
        Vector3 p  = ProjectOnPlane(vec, normal);
        float pLen = p.Magnitude();
        if (pLen < 1e-6f) return Zero();
        return p * (mag / pLen);
    }

    // Component-wise min / max
    static Vector3 Min(const Vector3& a, const Vector3& b) {
        return { a.x<b.x?a.x:b.x, a.y<b.y?a.y:b.y, a.z<b.z?a.z:b.z };
    }
    static Vector3 Max(const Vector3& a, const Vector3& b) {
        return { a.x>b.x?a.x:b.x, a.y>b.y?a.y:b.y, a.z>b.z?a.z:b.z };
    }

    // Scale component-wise
    static Vector3 Scale(const Vector3& a, const Vector3& b) {
        return { a.x*b.x, a.y*b.y, a.z*b.z };
    }

    // Clamp magnitude
    Vector3 ClampMagnitude(float maxLen) const {
        float sq = SqrMagnitude();
        if (sq > maxLen*maxLen) return Normalised() * maxLen;
        return *this;
    }

    // Move towards target by at most maxDelta
    static Vector3 MoveTowards(const Vector3& cur, const Vector3& tgt, float maxDelta) {
        Vector3 d = tgt - cur;
        float dist = d.Magnitude();
        if (dist <= maxDelta || dist < 1e-6f) return tgt;
        return cur + d * (maxDelta / dist);
    }

    // Smooth-damp (Unity-style)
    static Vector3 SmoothDamp(const Vector3& cur, const Vector3& target,
                               Vector3& vel, float smoothTime, float dt,
                               float maxSpeed = 1e9f)
    {
        smoothTime = (smoothTime < 0.0001f) ? 0.0001f : smoothTime;
        float omega = 2.f / smoothTime;
        float x0    = omega * dt;
        float exp_  = 1.f / (1.f + x0 + 0.48f*x0*x0 + 0.235f*x0*x0*x0);
        Vector3 delta  = cur - target;
        Vector3 maxD   = delta.ClampMagnitude(maxSpeed * smoothTime);
        Vector3 tmp    = (vel + maxD * omega) * dt;
        vel            = (vel - tmp * omega) * exp_;
        Vector3 out    = target + maxD - (delta - tmp) * exp_ ;
        // clamp overshoot
        if (Dot(target - cur, out - target) > 0.f) {
            out = target;
            vel = Vector3::Zero();
        }
        return out;
    }

    // Multiply by a 3×3 matrix stored column-major in a 4×4 float[16]
    Vector3 TransformDir(const float* m4) const {
        return {
            m4[0]*x + m4[4]*y + m4[8]*z,
            m4[1]*x + m4[5]*y + m4[9]*z,
            m4[2]*x + m4[6]*y + m4[10]*z
        };
    }

    float* Ptr() { return &x; }
    const float* Ptr() const { return &x; }
};

inline Vector3 operator*(float s, const Vector3& v) { return v * s; }


// ─────────────────────────────────────────────────────────────────────────────
// Vector4
// ─────────────────────────────────────────────────────────────────────────────
struct Vector4 {
    float x, y, z, w;

    Vector4()                              : x(0), y(0), z(0), w(0) {}
    Vector4(float x,float y,float z,float w): x(x),y(y),z(z),w(w) {}
    Vector4(const Vector3& v, float w)     : x(v.x),y(v.y),z(v.z),w(w) {}

    // Constants
    static Vector4 Zero() { return {0,0,0,0}; }
    static Vector4 One()  { return {1,1,1,1}; }

    // Arithmetic
    Vector4 operator+(const Vector4& o) const { return {x+o.x,y+o.y,z+o.z,w+o.w}; }
    Vector4 operator-(const Vector4& o) const { return {x-o.x,y-o.y,z-o.z,w-o.w}; }
    Vector4 operator*(float s)          const { return {x*s,  y*s,  z*s,  w*s};   }
    Vector4 operator/(float s)          const { return {x/s,  y/s,  z/s,  w/s};   }
    Vector4& operator+=(const Vector4& o)     { x+=o.x;y+=o.y;z+=o.z;w+=o.w; return *this; }
    Vector4& operator*=(float s)              { x*=s;  y*=s;  z*=s;  w*=s;   return *this; }
    Vector4  operator-() const               { return {-x,-y,-z,-w}; }

    // Magnitude
    float SqrMagnitude() const { return x*x+y*y+z*z+w*w; }
    float Magnitude()    const { return sqrtf(SqrMagnitude()); }

    Vector4 Normalised() const {
        float l = Magnitude();
        return (l > 1e-6f) ? Vector4(x/l,y/l,z/l,w/l) : Vector4::Zero();
    }

    static float Dot(const Vector4& a, const Vector4& b) {
        return a.x*b.x + a.y*b.y + a.z*b.z + a.w*b.w;
    }

    static Vector4 Lerp(const Vector4& a, const Vector4& b, float t) {
        return a + (b - a) * t;
    }

    // Extract xyz
    Vector3 XYZ() const { return {x, y, z}; }

    // Transform by 4×4 column-major matrix
    Vector4 Transform(const float* m) const {
        return {
            m[0]*x+m[4]*y+m[8]*z +m[12]*w,
            m[1]*x+m[5]*y+m[9]*z +m[13]*w,
            m[2]*x+m[6]*y+m[10]*z+m[14]*w,
            m[3]*x+m[7]*y+m[11]*z+m[15]*w
        };
    }

    float* Ptr() { return &x; }
    const float* Ptr() const { return &x; }
};

inline Vector4 operator*(float s, const Vector4& v) { return v * s; }

// ─────────────────────────────────────────────────────────────────────────────
// Free-function declarations (implemented in math/Vectors.cpp)
// ─────────────────────────────────────────────────────────────────────────────
float   Vector2SignedAngle     (const Vector2& from, const Vector2& to);
Vector3 Vector3Slerp           (const Vector3& a, const Vector3& b, float t);
void    OrthoNormalBasis       (const Vector3& N, Vector3& T, Vector3& B);
Vector3 ClosestPointOnSegment  (const Vector3& a, const Vector3& b, const Vector3& p);
Vector3 ClosestPointOnAABB     (const Vector3& mn, const Vector3& mx, const Vector3& p);
Vector3 ClosestPointOnTriangle (const Vector3& p,
                                const Vector3& a,
                                const Vector3& b,
                                const Vector3& c);
// Returns squared distance between closest points on segments p1->p2 and q1->q2.
float   SegmentSegmentDistSq   (const Vector3& p1, const Vector3& p2,
                                const Vector3& q1, const Vector3& q2,
                                float& s, float& t);

} // namespace TDWorld
