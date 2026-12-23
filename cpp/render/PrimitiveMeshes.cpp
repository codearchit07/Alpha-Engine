// =============================================================================
// render/PrimitiveMeshes.cpp  -  built-in meshes for Cube3D and Capsule3D nodes
//   Cube    1 x 1 x 1 m, centred on the origin.
//   Capsule 2 m tall (axis Y), radius 0.5 m, centred on the origin: a 1 m cylinder with a hemisphere on each end.
// The node's scale sizes them. One solid colour each; the same colour is the same mesh.
// =============================================================================
#include "render/RenderInternal.h"
#include <math.h>
#include <vector>

static unsigned char to8(float c) { return (unsigned char)(c <= 0.f ? 0 : c >= 1.f ? 255 : (int)(c * 255.f + 0.5f)); }

// Registers a triangle list (3 vertices per triangle, counter-clockwise from outside) as a one-material mesh.
static int registerPrimitive(const char* key, const std::vector<GPUVert>& vert, float r, float g, float b) {
    for (int i = 0; i < gMeshCount; i++)
        if (!strcmp(gMeshes[i].file, key)) return i;
    if (gMeshCount >= MAX_MESHES) { LOGE("MAX_MESHES"); return -1; }
    const int n = (int)vert.size();

    Mesh* m = &gMeshes[gMeshCount];
    memset(m, 0, sizeof(Mesh));
    strncpy(m->file, key, 127);

    // a 4x4 solid texture: a 1x1 one returns white on some Android GLES2 drivers
    unsigned char px[4 * 4 * 4];
    for (int i = 0; i < 16; i++) { px[i*4] = to8(r); px[i*4+1] = to8(g); px[i*4+2] = to8(b); px[i*4+3] = 255; }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 4, 4, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);

    m->matCount = 1;
    strncpy(m->mats[0].name, key, 63);
    m->mats[0].tex = tex;
    m->partCount = 1;
    m->parts[0] = {0, n, 0};

    m->triCount = n / 3;
    m->ctris = MM_ALLOC_T(TDWorld::ColTri, m->triCount);
    float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
    for (int t = 0; t < m->triCount; t++) {
        const GPUVert* v = &vert[t * 3];
        m->ctris[t] = {{v[0].x, v[0].y, v[0].z}, {v[1].x, v[1].y, v[1].z}, {v[2].x, v[2].y, v[2].z}};
    }
    for (const GPUVert& v : vert) {
        const float p[3] = {v.x, v.y, v.z};
        for (int k = 0; k < 3; k++) { if (p[k] < lo[k]) lo[k] = p[k]; if (p[k] > hi[k]) hi[k] = p[k]; }
    }
    m->aabbMin = {lo[0], lo[1], lo[2]};
    m->aabbMax = {hi[0], hi[1], hi[2]};

    m->cpuVerts = MM_ALLOC_T(GPUVert, n);
    memcpy(m->cpuVerts, vert.data(), sizeof(GPUVert) * n);
    glGenBuffers(1, &m->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(GPUVert) * n, vert.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    m->vertCount = n;
    return gMeshCount++;
}

int API_createCubeMesh(float r, float g, float b) {
    char key[32];
    snprintf(key, sizeof(key), "cube:%02x%02x%02x", to8(r), to8(g), to8(b));

    // face = outward normal n and tangents u, v with u x v = n, so (0,1,2)(0,2,3) is counter-clockwise from outside
    static const float F[6][9] = {
        { 1, 0, 0,   0, 1, 0,   0, 0, 1},
        {-1, 0, 0,   0, 0, 1,   0, 1, 0},
        { 0, 1, 0,   0, 0, 1,   1, 0, 0},
        { 0,-1, 0,   1, 0, 0,   0, 0, 1},
        { 0, 0, 1,   1, 0, 0,   0, 1, 0},
        { 0, 0,-1,   0, 1, 0,   1, 0, 0},
    };
    static const float CU[4] = {-1.f, 1.f, 1.f, -1.f}, CV[4] = {-1.f, -1.f, 1.f, 1.f};
    static const int   TRI[6] = {0, 1, 2, 0, 2, 3};

    std::vector<GPUVert> vert;
    for (int f = 0; f < 6; f++) {
        const float* a = F[f];
        for (int k = 0; k < 6; k++) {
            const int c = TRI[k];
            GPUVert gv = {};
            gv.x = a[0] * 0.5f + (a[3] * CU[c] + a[6] * CV[c]) * 0.5f;
            gv.y = a[1] * 0.5f + (a[4] * CU[c] + a[7] * CV[c]) * 0.5f;
            gv.z = a[2] * 0.5f + (a[5] * CU[c] + a[8] * CV[c]) * 0.5f;
            gv.nx = a[0]; gv.ny = a[1]; gv.nz = a[2];
            gv.u = CU[c] * 0.5f + 0.5f; gv.v = CV[c] * 0.5f + 0.5f;
            vert.push_back(gv);
        }
    }
    return registerPrimitive(key, vert, r, g, b);
}

int API_createCapsuleMesh(float r, float g, float b) {
    char key[32];
    snprintf(key, sizeof(key), "capsule:%02x%02x%02x", to8(r), to8(g), to8(b));

    const int   seg = 16, cap = 5;               // segments around, rings per hemisphere
    const float R = 0.5f, half = 0.5f;          // radius, half the cylinder length
    const float halfPi = 1.5707963f, twoPi = 6.2831853f;

    // profile from the top pole to the bottom pole: radius, height, and the profile normal (radial, vertical)
    struct P { float rad, y, nr, ny; };
    std::vector<P> prof;
    for (int k = 0; k <= cap; k++) { const float t = halfPi * k / cap; prof.push_back({R * sinf(t), half + R * cosf(t), sinf(t), cosf(t)}); }
    for (int k = 0; k <= cap; k++) { const float t = halfPi * k / cap; prof.push_back({R * cosf(t), -half - R * sinf(t), cosf(t), -sinf(t)}); }
    const int rings = (int)prof.size();

    auto vertex = [&](int ring, int s) {
        const float a = twoPi * s / seg, ca = cosf(a), sa = sinf(a);
        GPUVert v = {};
        v.x = prof[ring].rad * ca; v.y = prof[ring].y; v.z = prof[ring].rad * sa;
        v.nx = prof[ring].nr * ca; v.ny = prof[ring].ny; v.nz = prof[ring].nr * sa;
        v.u = (float)s / seg; v.v = (float)ring / (rings - 1);
        return v;
    };
    std::vector<GPUVert> vert;
    auto tri = [&](GPUVert a, GPUVert b2, GPUVert c) {
        // keep every triangle counter-clockwise seen from outside: its face normal must agree with the vertex normals
        const float ux = b2.x - a.x, uy = b2.y - a.y, uz = b2.z - a.z, vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        if (nx * (a.nx + b2.nx + c.nx) + ny * (a.ny + b2.ny + c.ny) + nz * (a.nz + b2.nz + c.nz) < 0.f) { GPUVert t = b2; b2 = c; c = t; }
        const float area2 = nx * nx + ny * ny + nz * nz;
        if (area2 < 1e-12f) return;               // the degenerate triangles at the poles
        vert.push_back(a); vert.push_back(b2); vert.push_back(c);
    };
    for (int i = 0; i + 1 < rings; i++)
        for (int s = 0; s < seg; s++) {
            const GPUVert a = vertex(i, s), b2 = vertex(i, s + 1), c = vertex(i + 1, s), d = vertex(i + 1, s + 1);
            tri(a, c, b2);
            tri(b2, c, d);
        }
    return registerPrimitive(key, vert, r, g, b);
}

// Quad3D: one horizontal rectangle, centred on the origin, width along X and depth along Z, normal +Y, counter-clockwise seen from above.
// The node's scale multiplies the size; a MeshCollider3D on it uses these two triangles.
int API_createQuadMesh(float r, float g, float b, float width, float depth) {
    if (!(width > 0.f)) width = 1.f;
    if (!(depth > 0.f)) depth = 1.f;
    char key[48];
    snprintf(key, sizeof(key), "quad:%02x%02x%02x:%gx%g", to8(r), to8(g), to8(b), width, depth);
    const float hx = width * 0.5f, hz = depth * 0.5f;
    // (u,v) on the cube's +Y face: u along +Z, v along +X, u x v = +Y
    static const float CU[4] = {-1.f, 1.f, 1.f, -1.f}, CV[4] = {-1.f, -1.f, 1.f, 1.f};
    static const int   TRI[6] = {0, 1, 2, 0, 2, 3};
    std::vector<GPUVert> vert;
    for (int k = 0; k < 6; k++) {
        const int c = TRI[k];
        GPUVert gv = {};
        gv.x = CV[c] * hx; gv.y = 0.f; gv.z = CU[c] * hz;
        gv.nx = 0.f; gv.ny = 1.f; gv.nz = 0.f;
        gv.u = CU[c] * 0.5f + 0.5f; gv.v = CV[c] * 0.5f + 0.5f;
        vert.push_back(gv);
    }
    return registerPrimitive(key, vert, r, g, b);
}
