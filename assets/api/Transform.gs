package AlphaEngine;
// A node's position / rotation (Euler degrees) / scale. Reached as node.Transform, or `transform` inside a NodeScript.
public native class Transform {
    public native Vector3 Position { get; set; }
    public native Vector3 Rotation { get; set; }
    public native Vector3 Scale    { get; set; }

    public native void Translate(Vector3 delta);
    public native void Rotate(Vector3 eulerDeltaDeg);
    public native void LookAt(Vector3 target);

    public native Vector3 Forward();
    public native Vector3 Right();
    public native Vector3 Up();
}
