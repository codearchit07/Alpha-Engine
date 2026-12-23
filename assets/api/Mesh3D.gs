package AlphaEngine;
// A node that owns a mesh. Without a Mesh3D a node has nothing to draw: create one with Scene.CreateMesh(name).
public native class Mesh3D : Node3D {
    // Queues the load: the mesh is there from the next drawn frame on (a script thread must not create GPU objects).
    // false only for an empty path.
    public native bool LoadMesh(cstring path);
    public native bool Visible { get; set; }
    // A silhouette outline: a flat-coloured shell drawn behind the mesh. OutlineColor = rgb 0..1; OutlineWidth = line thickness in percent of the screen height, the same on screen at any distance (0.3 = a thin ~2 px line; 0 = none).
    public native Vector3 OutlineColor { get; set; }
    public native float OutlineWidth { get; set; }
}
