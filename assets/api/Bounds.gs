package AlphaEngine;
// An axis-aligned box in world space (Collision3D.GetBounds()): a G# STRUCT (value type, no `new`).
//     Bounds b{Vector3{0, 1, 0}, Vector3{2, 2, 2}};     // centre, size
public struct Bounds {
    public Vector3 Center;
    public Vector3 Size;

    public Vector3 GetCenter() { return Center; }
    public Vector3 GetSize()   { return Size; }
    public Vector3 GetMin() { return Vector3{Center.X - Size.X * 0.5f, Center.Y - Size.Y * 0.5f, Center.Z - Size.Z * 0.5f}; }
    public Vector3 GetMax() { return Vector3{Center.X + Size.X * 0.5f, Center.Y + Size.Y * 0.5f, Center.Z + Size.Z * 0.5f}; }
    public bool Contains(Vector3 p) {
        return p.X >= Center.X - Size.X * 0.5f && p.X <= Center.X + Size.X * 0.5f
            && p.Y >= Center.Y - Size.Y * 0.5f && p.Y <= Center.Y + Size.Y * 0.5f
            && p.Z >= Center.Z - Size.Z * 0.5f && p.Z <= Center.Z + Size.Z * 0.5f;
    }
};
