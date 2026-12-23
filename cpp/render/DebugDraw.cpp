// =============================================================================
// render/DebugDraw.cpp  -  Hitbox wireframes (Settings > Show Hitboxes)
// (split out of the old render/*.cpp; shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
#include "render/RenderInternal.h"

// ── Debug hitbox wireframes (Settings → "Show Hitboxes") ────────────────────
// This flag/toggle existed in Settings but had no renderer behind it at
// all — this is that missing piece. Draws a simple 3-circle wireframe
// sphere (classic cheap technique: one circle per axis plane) at the given
// world position/radius/color. Geometry is rebuilt and re-uploaded each
// call since this only ever runs for a handful of enemies' head/body
// hitboxes per frame — not worth a persistent VBO.
static GLuint gDebugWireProg = 0;
static GLint  gDebugWireLocMVP = -1, gDebugWireLocColor = -1;
static GLuint gDebugWireVBO = 0;

static void ensureDebugWireShader() {
    if (gDebugWireProg) return;
    char* vsBuf; int vsSz; char* fsBuf; int fsSz;
    FileSystem::readFile("res://shaders/debug_wire.vert", &vsBuf, &vsSz);
    FileSystem::readFile("res://shaders/debug_wire.frag", &fsBuf, &fsSz);
    const char* vs = vsBuf;
    const char* fs = fsBuf;
    GLuint v = compileShader(GL_VERTEX_SHADER, vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    gDebugWireProg = glCreateProgram();
    glAttachShader(gDebugWireProg, v);
    glAttachShader(gDebugWireProg, f);
    glBindAttribLocation(gDebugWireProg, 0, "aPos");
    glLinkProgram(gDebugWireProg);
    glDeleteShader(v); glDeleteShader(f);
    FileSystem::freeBuffer(vsBuf);
    FileSystem::freeBuffer(fsBuf);
    gDebugWireLocMVP   = glGetUniformLocation(gDebugWireProg, "uMVP");
    gDebugWireLocColor = glGetUniformLocation(gDebugWireProg, "uColor");
    glGenBuffers(1, &gDebugWireVBO);
}

void API_drawDebugWireSphere(float cx, float cy, float cz, float radius,
                              float r, float g, float b, const float* viewProj) {
    ensureDebugWireShader();
    if (!gDebugWireProg) return;

    const int SEGS = 20;
    float verts[3 * SEGS * 3]; // 3 circles (XY, XZ, YZ planes) * SEGS points * xyz
    int idx = 0;
    for (int plane = 0; plane < 3; plane++) {
        for (int i = 0; i < SEGS; i++) {
            float a = (float)i / (float)SEGS * 6.2831853f;
            float s = sinf(a) * radius, c = cosf(a) * radius;
            float x=cx, y=cy, z=cz;
            if      (plane == 0) { x += c; y += s; }
            else if (plane == 1) { x += c; z += s; }
            else                 { y += c; z += s; }
            verts[idx++] = x; verts[idx++] = y; verts[idx++] = z;
        }
    }

    glUseProgram(gDebugWireProg);
    glUniformMatrix4fv(gDebugWireLocMVP, 1, GL_FALSE, viewProj);
    glUniform3f(gDebugWireLocColor, r, g, b);

    glBindBuffer(GL_ARRAY_BUFFER, gDebugWireVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, (void*)0);

    bool depthWasOn = glIsEnabled(GL_DEPTH_TEST);
    glDisable(GL_DEPTH_TEST);   // hitbox wireframes should show through geometry — that's the point of a debug view
    for (int plane = 0; plane < 3; plane++)
        glDrawArrays(GL_LINE_LOOP, plane * SEGS, SEGS);
    if (depthWasOn) glEnable(GL_DEPTH_TEST);

    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    // BUG FIX: this shares attribute location 0 with the scene shader's
    // aPos (see bindVBOAttribs — it sets glVertexAttribPointer but never
    // re-calls glEnableVertexAttribArray itself, relying on the attribute
    // having been left enabled by whoever drew last). Leaving location 0
    // disabled here meant every character node drawn AFTER a hitbox
    // wireframe in the same frame would silently render with a disabled
    // position attribute — no GL error, geometry just vanishes. Restore
    // the scene shader's program/attributes before returning, same pattern
    // API_drawSkybox already uses for the same reason.
    glUseProgram(API_gProg);
    if (API_loc_aPos  >= 0) glEnableVertexAttribArray(API_loc_aPos);
    if (API_loc_aNorm >= 0) glEnableVertexAttribArray(API_loc_aNorm);
    if (API_loc_aUV   >= 0) glEnableVertexAttribArray(API_loc_aUV);
}

// Same as API_drawDebugWireLines for geometry that does not change between frames: `pts` is uploaded to its own buffer only when
// `changed` is set or the buffer is gone (GL context lost); every other frame the draw reads the GPU copy.
void API_drawDebugWireLinesStatic(const float* pts, int pointCount, float r, float g, float b, const float* viewProj, bool changed) {
    if (!pts || pointCount < 2) return;
    ensureDebugWireShader();
    if (!gDebugWireProg) return;
    static GLuint sVbo = 0;
    const bool missing = (sVbo == 0) || !glIsBuffer(sVbo);
    if (missing) glGenBuffers(1, &sVbo);
    glUseProgram(gDebugWireProg);
    glUniformMatrix4fv(gDebugWireLocMVP, 1, GL_FALSE, viewProj);
    glUniform3f(gDebugWireLocColor, r, g, b);
    glBindBuffer(GL_ARRAY_BUFFER, sVbo);
    if (missing || changed) glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)pointCount * 3 * sizeof(float), pts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, (void*)0);
    const bool depthWasOn = glIsEnabled(GL_DEPTH_TEST);
    glDisable(GL_DEPTH_TEST);
    glDrawArrays(GL_LINES, 0, pointCount);
    if (depthWasOn) glEnable(GL_DEPTH_TEST);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(API_gProg);                       // restore the scene shader's state (see API_drawDebugWireSphere)
    if (API_loc_aPos  >= 0) glEnableVertexAttribArray(API_loc_aPos);
    if (API_loc_aNorm >= 0) glEnableVertexAttribArray(API_loc_aNorm);
    if (API_loc_aUV   >= 0) glEnableVertexAttribArray(API_loc_aUV);
}

void API_drawDebugWireLines(const float* pts, int pointCount, float r, float g, float b, const float* viewProj) {
    if (!pts || pointCount < 2) return;
    ensureDebugWireShader();
    if (!gDebugWireProg) return;
    glUseProgram(gDebugWireProg);
    glUniformMatrix4fv(gDebugWireLocMVP, 1, GL_FALSE, viewProj);
    glUniform3f(gDebugWireLocColor, r, g, b);
    glBindBuffer(GL_ARRAY_BUFFER, gDebugWireVBO);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)pointCount * 3 * sizeof(float), pts, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, (void*)0);
    const bool depthWasOn = glIsEnabled(GL_DEPTH_TEST);
    glDisable(GL_DEPTH_TEST);
    glDrawArrays(GL_LINES, 0, pointCount);
    if (depthWasOn) glEnable(GL_DEPTH_TEST);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glUseProgram(API_gProg);                       // restore the scene shader's state (see API_drawDebugWireSphere)
    if (API_loc_aPos  >= 0) glEnableVertexAttribArray(API_loc_aPos);
    if (API_loc_aNorm >= 0) glEnableVertexAttribArray(API_loc_aNorm);
    if (API_loc_aUV   >= 0) glEnableVertexAttribArray(API_loc_aUV);
}
