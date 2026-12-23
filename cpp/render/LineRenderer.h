// render/LineRenderer.h - draws ribbon triangles of Line3D nodes (the geometry is built in world/LineBuild.cpp).
#pragma once

struct LineDrawParams {
    bool         depthTest  = true;
    bool         depthWrite = false;
    bool         additive   = false;      // glow blending instead of alpha blending
    unsigned int texture    = 0;          // 0 = a flat colour
};

// verts: vertCount vertices of 9 floats (x y z  u v  r g b a), a triangle list. VP: column-major view-projection.
// Leaves the GL state (program, attributes, blend, depth mask, culling) the way the scene pass expects it.
void API_drawLineTriangles(const float* verts, int vertCount, const LineDrawParams& p, const float* VP);
