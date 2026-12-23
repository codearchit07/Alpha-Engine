package AlphaEngine;
// A poly-line drawn as a ribbon: beams, trails, ropes, laser sights. Use it in a scene or prefab:
//   <Line3D alpha:name="Beam" alpha:points="0,0,0; 0,0,-5" alpha:width="0.04" alpha:color="1,0.8,0.3,1" alpha:additive="true"/>
// Scene / prefab attributes (all optional): points ("x,y,z; x,y,z"), width, startWidth, endWidth, loop, worldSpace, smooth, smoothSegments,
// color ("r,g,b[,a]"), endColor, gradient, texture, textureMode (stretch|tile), uvScale, uvOffset, alignment (view|transform),
// capMode (open|round), joinMode (miter|bevel), additive, depthTest, depthWrite, renderQueue, castShadows, visible.
// Not supported: custom materials / shaders (a line has its own unlit shader), round joins, and shadows (a line never casts one).
public native class Line3D : Node3D {
    // ── geometry ──
    public native float Width { get; set; }          // both ends (reads the start)
    public native float StartWidth { get; set; }
    public native float EndWidth { get; set; }
    public native bool Loop { get; set; }            // connect the last point back to the first
    public native bool WorldSpace { get; set; }      // points are world coordinates; the node's transform is ignored
    public native bool Smooth { get; set; }          // a smooth (Catmull-Rom) curve through the points
    public native int PointCount();
    public native Vector3 GetPoint(int index);
    public native void SetPoint(int index, Vector3 point);   // an index past the end grows the line
    public native void AddPoint(Vector3 point);
    public native void RemovePoint(int index);
    public native void ClearPoints();
    public native void SetLine(Vector3 a, Vector3 b);        // exactly two points (the usual beam); allocation-free
    // ── appearance ──
    public native bool Gradient { get; set; }        // colour runs from Color (start) to EndColor
    public native void SetColor(float r, float g, float b, float a);
    public native void SetEndColor(float r, float g, float b, float a);
    public native void SetTexture(cstring asset);
    public native int TextureMode { get; set; }      // 0 = stretch over the whole line, 1 = tile (UVScale.x repeats per metre)
    public native void SetUVScale(float u, float v);
    public native void SetUVOffset(float u, float v);
    // ── rendering ──
    public native int Alignment { get; set; }        // 0 = faces the camera, 1 = lies along the node's up axis
    public native int CapMode { get; set; }          // 0 = open, 1 = round
    public native int JoinMode { get; set; }         // 0 = miter, 1 = bevel
    public native bool Visible { get; set; }
    public native bool Additive { get; set; }        // glow blending
    public native bool DepthTest { get; set; }
    public native bool DepthWrite { get; set; }
    public native int RenderQueue { get; set; }      // lower first
    public native bool CastShadows { get; set; }     // accepted, but a line never casts a shadow
}
