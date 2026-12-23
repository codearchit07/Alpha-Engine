#pragma once
#include <GLES2/gl2.h>
#include <vector>
#include <cstddef>

// ── Render modes (must match fragment shader) ─────────────────────────────────
static const float MODE_SOLID  = 0;
static const float MODE_TEXT   = 1;
static const float MODE_IMAGE  = 2;
static const float MODE_ROUND  = 3;
static const float MODE_SHADOW = 4;
static const float MODE_RING   = 5;   // rounded-rect OUTLINE (stroke) — see Batch::strokeQuad

#include "Color.h"

struct Vertex {
    float x, y;       // screen position
    float u, v;       // UV
    float lx, ly;     // local pos (from center)
    float hw, hh;     // half-size
    float r, g, b, a; // color
    float mode;
    float radius;
};

struct DrawCmd {
    int    vertStart;
    int    vertCount;
    GLuint tex;
    int    layer;
};

class Batch {
public:
    static const int MAX_VERTS = 131072; // 128K

    void init();
    void destroy();
    void begin();
    void flush();

    // Submit a quad (two triangles). All overloads funnel through this.
    void quad(float x, float y, float w, float h,
              float u0, float v0, float u1, float v1,
              Color tl, Color tr, Color bl, Color br,
              float mode, float radius,
              GLuint tex, int layer);

    // Solid-color shorthand
    void quad(float x, float y, float w, float h,
              Color c, float mode, float radius,
              GLuint tex, int layer) {
        quad(x,y,w,h, 0,0,1,1, c,c,c,c, mode,radius,tex,layer);
    }

    // Soft-shadow quad.
    // vx,vy,vw,vh  = the VIEW's own rect (not expanded).
    // sdx,sdy      = shadow offset in screen pixels.
    // blur         = shadow spread / blur radius in screen pixels.
    // c            = shadow color (alpha already pre-multiplied by view alpha).
    // cornerRadius = view's own corner radius (not expanded).
    // Internally the quad is expanded by 'blur' on every side so the fade
    // is fully visible, while the SDF measures from the ORIGINAL view edge.
    // Rounded-rectangle outline (a true stroke, anti-aliased): only the band of
    // `strokeW` pixels just INSIDE the edge is drawn, so a translucent fill under it
    // is not tinted. vx,vy,vw,vh = the view rect, cornerRadius = its corner radius.
    void strokeQuad(float vx, float vy, float vw, float vh,
                    float strokeW, Color c, float cornerRadius, int layer);

    void shadowQuad(float vx, float vy, float vw, float vh,
                    float sdx, float sdy, float blur,
                    Color c, float cornerRadius, int layer);

    // ── Gradient quads (no extra shader needed) ───────────────────
    // Triangle fan from center — produces true radial gradient.
    // 4 triangles × 3 vertices = 12 vertices.
    void radialGradientQuad(float x, float y, float w, float h,
                             Color centerColor, Color edgeColor,
                             float cornerRadius, int layer, int segments = 12);

    // Angular gradient — N thin quads rotating around center.
    void angularGradientQuad(float x, float y, float w, float h,
                              Color fromColor, Color toColor,
                              float startAngle, int layer, int segments = 16);

    // Raw triangle list (for gradient fans, etc.)
    // verts must be pre-built Vertex structs.
    void tris(const Vertex* v, int count, GLuint tex, int layer);

    // Screen resolution (must be set before first flush)
    float screenW = 1920, screenH = 1080;

    // Global X offset — set by ScreenManager for slide transitions
    float globalOffsetX = 0;
    GLuint program  = 0;

private:
    Vertex verts[MAX_VERTS];
    int    vertCount = 0;
    bool   needsSort = false;
    std::vector<DrawCmd> cmds;
    GLuint vbo      = 0;
    GLuint whiteTex = 0;

    void sortCmds();
    void drawCmds();

    GLint aPos=-1, aUV=-1, aLocalPos=-1, aHalfSize=-1;
    GLint aColor=-1, aMode=-1, aRadius=-1;
    GLint uScreen=-1, uTex=-1;

    void addVertex(float x, float y, float u, float v,
                   float lx, float ly, float hw, float hh,
                   Color c, float mode, float radius);
};

extern Batch gBatch;
