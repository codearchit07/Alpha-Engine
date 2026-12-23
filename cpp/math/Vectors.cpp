// =============================================================================
// math/Vectors.cpp  —  Non-inline Vector math helpers  (TDWorld)
// =============================================================================
// Everything that is small and called in hot paths is already inline in
// math/Vectors.h.  This file provides the heavier or less-frequently-called ops.
// =============================================================================

#include "math/Vectors.h"
#include <math.h>

namespace TDWorld {

// ─────────────────────────────────────────────────────────────────────────────
// Vector2 helpers
// ─────────────────────────────────────────────────────────────────────────────

// Signed angle from 'from' to 'to' in degrees (positive = CCW)
float Vector2SignedAngle(const Vector2& from, const Vector2& to)
{
    float cross = from.x * to.y - from.y * to.x;
    float dot   = Vector2::Dot(from.Normalised(), to.Normalised());
    dot = (dot < -1.f) ? -1.f : (dot > 1.f ? 1.f : dot);
    float angle = acosf(dot) * (180.f / 3.14159265f);
    return (cross < 0.f) ? -angle : angle;
}

// ─────────────────────────────────────────────────────────────────────────────
// Vector3 helpers
// ─────────────────────────────────────────────────────────────────────────────

// Spherical linear interpolation between two unit vectors.
// t = 0 → a,  t = 1 → b.
Vector3 Vector3Slerp(const Vector3& a, const Vector3& b, float t)
{
    float dot = Vector3::Dot(a.Normalised(), b.Normalised());
    dot = (dot < -1.f) ? -1.f : (dot > 1.f ? 1.f : dot);

    float theta = acosf(dot) * t;
    Vector3 rel = (b - a * dot).Normalised();

    return a * cosf(theta) + rel * sinf(theta);
}

// Build an orthonormal basis from a given normal (Gram-Schmidt).
// Writes tangent T and bitangent B perpendicular to N.
void OrthoNormalBasis(const Vector3& N, Vector3& T, Vector3& B)
{
    // Pick a helper vector that is not collinear with N
    Vector3 helper = (fabsf(N.x) < 0.9f) ? Vector3(1,0,0) : Vector3(0,1,0);
    T = Vector3::Cross(N, helper).Normalised();
    B = Vector3::Cross(N, T);
}

// Closest point on segment (a→b) to point p.
Vector3 ClosestPointOnSegment(const Vector3& a, const Vector3& b, const Vector3& p)
{
    Vector3 ab   = b - a;
    float   len2 = ab.SqrMagnitude();
    if (len2 < 1e-10f) return a;
    float t = Vector3::Dot(p - a, ab) / len2;
    if (t < 0.f) t = 0.f; else if (t > 1.f) t = 1.f;
    return a + ab * t;
}

// Closest point on an axis-aligned box (min/max) to point p.
Vector3 ClosestPointOnAABB(const Vector3& min, const Vector3& max, const Vector3& p)
{
    auto clamp1 = [](float v, float lo, float hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    };
    return {
        clamp1(p.x, min.x, max.x),
        clamp1(p.y, min.y, max.y),
        clamp1(p.z, min.z, max.z)
    };
}

// Closest point on triangle (Ericson, Real-Time Collision Detection §5.1.5).
Vector3 ClosestPointOnTriangle(const Vector3& p,
                                const Vector3& a,
                                const Vector3& b,
                                const Vector3& c)
{
    Vector3 ab = b - a,  ac = c - a,  ap = p - a;
    float d1 = Vector3::Dot(ab, ap), d2 = Vector3::Dot(ac, ap);
    if (d1 <= 0.f && d2 <= 0.f) return a;

    Vector3 bp = p - b;
    float d3 = Vector3::Dot(ab, bp), d4 = Vector3::Dot(ac, bp);
    if (d3 >= 0.f && d4 <= d3) return b;

    float vc = d1*d4 - d3*d2;
    if (vc <= 0.f && d1 >= 0.f && d3 <= 0.f)
        return a + ab * (d1 / (d1 - d3));

    Vector3 cp = p - c;
    float d5 = Vector3::Dot(ab, cp), d6 = Vector3::Dot(ac, cp);
    if (d6 >= 0.f && d5 <= d6) return c;

    float vb = d5*d2 - d1*d6;
    if (vb <= 0.f && d2 >= 0.f && d6 <= 0.f)
        return a + ac * (d2 / (d2 - d6));

    float va = d3*d6 - d5*d4;
    if (va <= 0.f && (d4-d3) >= 0.f && (d5-d6) >= 0.f) {
        float w = (d4-d3) / ((d4-d3) + (d5-d6));
        return b + (c - b) * w;
    }
    float denom = 1.f / (va + vb + vc);
    float v = vb * denom, w = vc * denom;
    return a + ab * v + ac * w;
}

// Minimum distance squared between segments (p1→p2) and (q1→q2).
// Returns squared distance; s/t are parametric positions on each segment.
float SegmentSegmentDistSq(const Vector3& p1, const Vector3& p2,
                            const Vector3& q1, const Vector3& q2,
                            float& s, float& t)
{
    Vector3 d1 = p2 - p1;
    Vector3 d2 = q2 - q1;
    Vector3 r  = p1 - q1;

    float a = d1.SqrMagnitude();
    float e = d2.SqrMagnitude();
    float f = Vector3::Dot(d2, r);

    if (a < 1e-8f) {
        s = 0.f;
        t = (e > 1e-8f) ? (f / e) : 0.f;
        t = (t < 0.f) ? 0.f : (t > 1.f ? 1.f : t);
    } else {
        float c = Vector3::Dot(d1, r);
        if (e < 1e-8f) {
            t = 0.f;
            s = (-c / a);
            s = (s < 0.f) ? 0.f : (s > 1.f ? 1.f : s);
        } else {
            float b_    = Vector3::Dot(d1, d2);
            float denom = a*e - b_*b_;
            if (denom > 1e-8f) {
                s = (b_*f - c*e) / denom;
                s = (s < 0.f) ? 0.f : (s > 1.f ? 1.f : s);
            } else {
                s = 0.f;
            }
            t = (b_*s + f) / e;
            if (t < 0.f) {
                t = 0.f;
                s = (-c / a);
                s = (s < 0.f) ? 0.f : (s > 1.f ? 1.f : s);
            } else if (t > 1.f) {
                t = 1.f;
                s = ((b_ - c) / a);
                s = (s < 0.f) ? 0.f : (s > 1.f ? 1.f : s);
            }
        }
    }
    Vector3 cp1 = p1 + d1 * s;
    Vector3 cp2 = q1 + d2 * t;
    return (cp1 - cp2).SqrMagnitude();
}

} // namespace TDWorld
