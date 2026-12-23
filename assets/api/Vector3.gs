package AlphaEngine;
// Vector3: a G# STRUCT - a value type. Copied on assignment, on pass and on return; never null; no `new`.
//     Vector3 a{1, 2, 3};           // fields in order        Vector3 z{};  // all zero
//     Vector3 b = a;  b.X = 9;      // a is unchanged
//     Vector3 c = Vector3{Y: 2};    // by field name
//     Vector3 sum = a + b * 2.0f;
// The engine converts it at the native boundary (Runtime/StructCodec.h), so `transform.Position` hands you a copy and
// `transform.Position = v` copies it back. Mutating the copy never moves the node: assign it back.
public struct Vector3 {
    public float X;
    public float Y;
    public float Z;

    public float Length()   { return Math.Sqrt(X * X + Y * Y + Z * Z); }
    public Vector3 Normalize() {
        float l = Math.Sqrt(X * X + Y * Y + Z * Z);
        if (l > 0.0f) { return Vector3{X / l, Y / l, Z / l}; }
        return Vector3{};
    }
    public float Dot(Vector3 o)     { return X * o.X + Y * o.Y + Z * o.Z; }
    public Vector3 Cross(Vector3 o) { return Vector3{Y * o.Z - Z * o.Y, Z * o.X - X * o.Z, X * o.Y - Y * o.X}; }

    // a + (b - a) * t, with t clamped to 0..1
    public static Vector3 Lerp(Vector3 a, Vector3 b, float t) {
        if (t < 0.0f) { t = 0.0f; }
        if (t > 1.0f) { t = 1.0f; }
        return Vector3{a.X + (b.X - a.X) * t, a.Y + (b.Y - a.Y) * t, a.Z + (b.Z - a.Z) * t};
    }

    // (properties, not static fields: a static field of a struct type is not supported by the VM yet)
    public static Vector3 Zero    { get { return Vector3{0.0f, 0.0f, 0.0f}; } }
    public static Vector3 Up      { get { return Vector3{0.0f, 1.0f, 0.0f}; } }
    public static Vector3 Forward { get { return Vector3{0.0f, 0.0f, 1.0f}; } }
    public static Vector3 Right   { get { return Vector3{1.0f, 0.0f, 0.0f}; } }

    public static Vector3 operator+(Vector3 a, Vector3 b) { return Vector3{a.X + b.X, a.Y + b.Y, a.Z + b.Z}; }
    public static Vector3 operator-(Vector3 a, Vector3 b) { return Vector3{a.X - b.X, a.Y - b.Y, a.Z - b.Z}; }
    public static Vector3 operator*(Vector3 a, float s)   { return Vector3{a.X * s, a.Y * s, a.Z * s}; }
    public static Vector3 operator/(Vector3 a, float s)   { return Vector3{a.X / s, a.Y / s, a.Z / s}; }
    public static bool operator==(Vector3 a, Vector3 b)   { return a.X == b.X && a.Y == b.Y && a.Z == b.Z; }
    public static bool operator!=(Vector3 a, Vector3 b)   { return !(a.X == b.X && a.Y == b.Y && a.Z == b.Z); }
};
