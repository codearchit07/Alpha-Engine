#include "Batch.h"
#include <android/log.h>
#include <algorithm>
#include <cstring>

#define TAG "Batch"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#include "foundation/Profiler.h"
#define LOGI(...) ((void)0)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

Batch gBatch;

// ── Uber vertex shader ────────────────────────────────────────────────────────
static const char* VS = R"(
uniform   vec2  uScreen;
attribute vec2  aPos;
attribute vec2  aUV;
attribute vec2  aLocalPos;
attribute vec2  aHalfSize;
attribute vec4  aColor;
attribute float aMode;
attribute float aRadius;

varying vec2  vUV;
varying vec2  vLocalPos;
varying vec2  vHalfSize;
varying vec4  vColor;
varying float vMode;
varying float vRadius;

void main(){
    vec2 ndc = (aPos / uScreen) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
    vUV       = aUV;
    vLocalPos = aLocalPos;
    vHalfSize = aHalfSize;
    vColor    = aColor;
    vMode     = aMode;
    vRadius   = aRadius;
}
)";

// ── Uber fragment shader ──────────────────────────────────────────────────────
static const char* FS = R"(
#extension GL_OES_standard_derivatives : enable
precision highp float;

varying vec2  vUV;
varying vec2  vLocalPos;
varying vec2  vHalfSize;
varying vec4  vColor;
varying float vMode;
varying float vRadius;

uniform sampler2D uTex;

float roundedBoxSDF(vec2 lp, vec2 hs, float r){
    vec2 q = abs(lp) - hs + r;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

void main(){
    // Early discard — skip all work for fully transparent pixels
    if(vColor.a < 0.004) discard;

    int m = int(vMode + 0.5);

    if(m == 0){
        gl_FragColor = vColor;

    } else if(m == 1){
        // Text — sample alpha from font atlas
        float a = texture2D(uTex, vUV).a;
        if(a < 0.01) discard;
        gl_FragColor = vec4(vColor.rgb, vColor.a * a);

    } else if(m == 2){
        // Image — RGBA texture tinted by vertex color
        vec4 tex = texture2D(uTex, vUV);
        if(tex.a < 0.004) discard;
        gl_FragColor = tex * vColor;

    } else if(m == 3){
        // Rounded rect — SDF AA
        float r = max(vRadius, 0.5);
        float d = roundedBoxSDF(vLocalPos, vHalfSize, r);
        #ifdef GL_OES_standard_derivatives
            float aa = fwidth(d) * 0.75;
        #else
            float aa = 0.75;
        #endif
        float alpha = 1.0 - smoothstep(-aa, aa, d);
        if(alpha < 0.005) discard;
        gl_FragColor = vec4(vColor.rgb, vColor.a * alpha);

    } else if(m == 4){
        // Soft shadow — SDF measured from the ORIGINAL view edge.
        //   vHalfSize = original view half-size  (NOT the expanded quad).
        //   vRadius   = original corner radius   (NOT cornerRadius + blur).
        //   vUV.x     = blur spread in px, stored uniformly at every vertex.
        // d < 0 : inside view body  → full shadow (covered by view background)
        // d = 0 : exactly at edge   → full shadow
        // d = blur : one blur-radius outside → transparent
        float r    = max(vRadius, 0.0);
        float blur = max(vUV.x,   1.0);
        float d    = roundedBoxSDF(vLocalPos, vHalfSize, r);
        float alpha = 1.0 - smoothstep(0.0, blur, d);
        if(alpha < 0.004) discard;
        gl_FragColor = vec4(vColor.rgb, vColor.a * alpha);

    } else if(m == 5){
        // Outline (stroke) of a rounded rect: the band [-strokeW, 0] of the SDF.
        //   vUV.x = stroke width in px (stored uniformly at every vertex).
        float r  = max(vRadius, 0.5);
        float d  = roundedBoxSDF(vLocalPos, vHalfSize, r);
        #ifdef GL_OES_standard_derivatives
            float aa = fwidth(d) * 0.75;
        #else
            float aa = 0.75;
        #endif
        float w      = max(vUV.x, 0.5);
        float outerA = 1.0 - smoothstep(-aa, aa, d);
        float innerA = smoothstep(-w - aa, -w + aa, d);
        float alpha  = outerA * innerA;
        if(alpha < 0.005) discard;
        gl_FragColor = vec4(vColor.rgb, vColor.a * alpha);

    } else {
        gl_FragColor = vColor;
    }
}
)";

// ── Helpers ───────────────────────────────────────────────────────────────────
static GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if(!ok){ char log[512]; glGetShaderInfoLog(s, 512, nullptr, log); LOGE("Shader: %s", log); }
    return s;
}

// ── Batch::init ───────────────────────────────────────────────────────────────
void Batch::init() {
    // BUG FIX: init() is called both on first boot (program/vbo/whiteTex are
    // already 0 — these deletes were no-ops) AND from reinit() after a real
    // EGL context loss (CompatRenderer::reboot()). In the second case,
    // `program`/`vbo`/`whiteTex` are handle *numbers* left over from the
    // OLD, already-destroyed context. That context tore down every GL object
    // itself; the numbers are not valid names in the new context.
    //
    // Calling glDeleteProgram/glDeleteBuffers/glDeleteTextures with those
    // stale numbers is undefined behaviour from the new context's point of
    // view. Depending on the driver this is silently ignored, logs
    // GL_INVALID_VALUE, OR — worst case — actually deletes a live object in
    // the new context that happens to reuse the same low integer (GL name
    // allocators commonly hand out 1, 2, 3... again after a fresh context is
    // created). That is exactly the kind of bug that manifests as different
    // crashes on different GPU drivers, and as objects randomly losing their
    // geometry/shader right after an Activity resume that triggered a
    // context recreation.
    //
    // Fix: never delete — just forget the stale numbers, the same pattern
    // already used correctly by Font::reloadTexture() elsewhere in this
    // codebase.
    program = 0; vbo = 0; whiteTex = 0;

    GLuint vs = compileShader(GL_VERTEX_SHADER,   VS);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, FS);
    program = glCreateProgram();
    glAttachShader(program, vs);
    glAttachShader(program, fs);
    glLinkProgram(program);
    GLint ok; glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if(!ok){ char log[512]; glGetProgramInfoLog(program,512,nullptr,log); LOGE("Link: %s",log); }
    glDeleteShader(vs);
    glDeleteShader(fs);

    aPos      = glGetAttribLocation (program, "aPos");
    aUV       = glGetAttribLocation (program, "aUV");
    aLocalPos = glGetAttribLocation (program, "aLocalPos");
    aHalfSize = glGetAttribLocation (program, "aHalfSize");
    aColor    = glGetAttribLocation (program, "aColor");
    aMode     = glGetAttribLocation (program, "aMode");
    aRadius   = glGetAttribLocation (program, "aRadius");
    uScreen   = glGetUniformLocation(program, "uScreen");
    uTex      = glGetUniformLocation(program, "uTex");

    // Allocate VBO
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, MAX_VERTS * sizeof(Vertex), nullptr, GL_STREAM_DRAW);

    // Set vertex attrib pointers ONCE here — they persist as long as vbo is bound.
    // Never call glVertexAttribPointer or Enable/Disable per-flush.
    const int stride = sizeof(Vertex);
    #define OFFSET(f) ((void*)offsetof(Vertex, f))
    glEnableVertexAttribArray(aPos);
    glEnableVertexAttribArray(aUV);
    glEnableVertexAttribArray(aLocalPos);
    glEnableVertexAttribArray(aHalfSize);
    glEnableVertexAttribArray(aColor);
    glEnableVertexAttribArray(aMode);
    glEnableVertexAttribArray(aRadius);
    glVertexAttribPointer(aPos,      2, GL_FLOAT, GL_FALSE, stride, OFFSET(x));
    glVertexAttribPointer(aUV,       2, GL_FLOAT, GL_FALSE, stride, OFFSET(u));
    glVertexAttribPointer(aLocalPos, 2, GL_FLOAT, GL_FALSE, stride, OFFSET(lx));
    glVertexAttribPointer(aHalfSize, 2, GL_FLOAT, GL_FALSE, stride, OFFSET(hw));
    glVertexAttribPointer(aColor,    4, GL_FLOAT, GL_FALSE, stride, OFFSET(r));
    glVertexAttribPointer(aMode,     1, GL_FLOAT, GL_FALSE, stride, OFFSET(mode));
    glVertexAttribPointer(aRadius,   1, GL_FLOAT, GL_FALSE, stride, OFFSET(radius));

    // 1×1 white fallback texture
    glGenTextures(1, &whiteTex);
    glBindTexture(GL_TEXTURE_2D, whiteTex);
    unsigned char white[4] = {255,255,255,255};
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);

    LOGI("Batch init — vbo=%u program=%u whiteTex=%u", vbo, program, whiteTex);
}

void Batch::destroy() {
    glDeleteBuffers(1, &vbo);
    glDeleteProgram(program);
    glDeleteTextures(1, &whiteTex);
}

void Batch::begin() {
    vertCount = 0;
    cmds.clear();
    needsSort = false;
}

// ── Batch::quad ───────────────────────────────────────────────────────────────
void Batch::quad(
    float x, float y, float w, float h,
    float u0, float v0, float u1, float v1,
    Color tl, Color tr, Color bl, Color br,
    float mode, float radius,
    GLuint tex, int layer)
{
    if(vertCount + 6 > MAX_VERTS) flush();

    // Apply global slide offset so ALL nested children slide with screen transition
    x += globalOffsetX;

    float hw = w * 0.5f, hh = h * 0.5f;
    float cx_ = x + hw,   cy_ = y + hh;

    int start = vertCount;
    // TL
    verts[vertCount++] = {x,   y,   u0,v0, -hw,-hh, hw,hh, tl.r,tl.g,tl.b,tl.a, mode,radius};
    // TR
    verts[vertCount++] = {x+w, y,   u1,v0,  hw,-hh, hw,hh, tr.r,tr.g,tr.b,tr.a, mode,radius};
    // BL
    verts[vertCount++] = {x,   y+h, u0,v1, -hw, hh, hw,hh, bl.r,bl.g,bl.b,bl.a, mode,radius};
    // TR (degenerate second triangle)
    verts[vertCount++] = {x+w, y,   u1,v0,  hw,-hh, hw,hh, tr.r,tr.g,tr.b,tr.a, mode,radius};
    // BR
    verts[vertCount++] = {x+w, y+h, u1,v1,  hw, hh, hw,hh, br.r,br.g,br.b,br.a, mode,radius};
    // BL
    verts[vertCount++] = {x,   y+h, u0,v1, -hw, hh, hw,hh, bl.r,bl.g,bl.b,bl.a, mode,radius};

    // Merge with previous cmd if same tex & layer (they're always contiguous)
    if(!cmds.empty()) {
        DrawCmd& last = cmds.back();
        if(last.tex == tex && last.layer == layer) {
            last.vertCount += 6;
            return;
        }
        // Only trigger sort when a later quad has a LOWER layer than the previous.
        // tex changes within the same layer must NOT trigger a sort — doing so
        // would cause the sort to group all same-tex quads together, breaking
        // the shadow → background → text submission order within each view.
        if(last.layer > layer)
            needsSort = true;
    }
    cmds.push_back({start, 6, tex, layer});
}

// ── Batch::flush ──────────────────────────────────────────────────────────────
void Batch::flush() {
    if(vertCount == 0) return;

    // Sort only when quads were submitted out of layer order (most frames: skip).
    // IMPORTANT: sort key is ONLY layer — never tex.
    // Sorting by (layer, tex) would group all atlas-texture quads (text) after
    // all white-texture quads (backgrounds) within the same layer, making every
    // text label render on top of every background regardless of view order.
    // Submission order within the same layer is always the correct draw order.
    if(needsSort) {
        std::stable_sort(cmds.begin(), cmds.end(), [](const DrawCmd& a, const DrawCmd& b){
            return a.layer < b.layer;
        });
        needsSort = false;
    }

    // ── Upload vertex data ────────────────────────────────────────────────────
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    // Buffer orphaning with the EXACT size: the driver hands back fresh memory without a stall, and only what is used is allocated and copied.
    // (It used to orphan the whole MAX_VERTS buffer - 7.3 MB - and then sub-upload the few KB in use, once per flush, several flushes a frame.)
    glBufferData(GL_ARRAY_BUFFER, vertCount * sizeof(Vertex), verts, GL_STREAM_DRAW);

    glUseProgram(program);
    glUniform2f(uScreen, screenW, screenH);
    glUniform1i(uTex, 0);

    // ── Re-establish attrib pointers every flush ──────────────────────────────
    // GLES2 has no VAOs: glVertexAttribPointer state is global. Any external
    // code (3D renderer, resetForUI) can overwrite or disable these between
    // flushes. Restoring them here makes flush() fully self-contained.
    const int stride2 = sizeof(Vertex);
    #define BOFFSET(f) ((void*)offsetof(Vertex, f))
    glEnableVertexAttribArray(aPos);      glVertexAttribPointer(aPos,      2, GL_FLOAT, GL_FALSE, stride2, BOFFSET(x));
    glEnableVertexAttribArray(aUV);       glVertexAttribPointer(aUV,       2, GL_FLOAT, GL_FALSE, stride2, BOFFSET(u));
    glEnableVertexAttribArray(aLocalPos); glVertexAttribPointer(aLocalPos, 2, GL_FLOAT, GL_FALSE, stride2, BOFFSET(lx));
    glEnableVertexAttribArray(aHalfSize); glVertexAttribPointer(aHalfSize, 2, GL_FLOAT, GL_FALSE, stride2, BOFFSET(hw));
    glEnableVertexAttribArray(aColor);    glVertexAttribPointer(aColor,    4, GL_FLOAT, GL_FALSE, stride2, BOFFSET(r));
    glEnableVertexAttribArray(aMode);     glVertexAttribPointer(aMode,     1, GL_FLOAT, GL_FALSE, stride2, BOFFSET(mode));
    glEnableVertexAttribArray(aRadius);   glVertexAttribPointer(aRadius,   1, GL_FLOAT, GL_FALSE, stride2, BOFFSET(radius));

    glActiveTexture(GL_TEXTURE0);
    GLuint boundTex = (GLuint)-1;

    for(const DrawCmd& cmd : cmds) {
        if(cmd.tex != boundTex) {
            glBindTexture(GL_TEXTURE_2D, cmd.tex ? cmd.tex : whiteTex);
            boundTex = cmd.tex;
        }
        (Prof::countDraw(GL_TRIANGLES, cmd.vertCount), glDrawArrays(GL_TRIANGLES, 0 + cmd.vertStart, cmd.vertCount));
    }

    vertCount = 0;
    cmds.clear();
}

// ── Raw triangle list submission ──────────────────────────────────────────────
void Batch::tris(const Vertex* v, int count, GLuint tex, int layer) {
    if(count <= 0) return;
    if(vertCount + count > MAX_VERTS) flush();

    int start = vertCount;
    for(int i = 0; i < count; i++) {
        verts[vertCount] = v[i];
        verts[vertCount].x += globalOffsetX;
        vertCount++;
    }

    if(!cmds.empty()) {
        DrawCmd& last = cmds.back();
        if(last.tex == tex && last.layer == layer) {
            last.vertCount += count;
            return;
        }
        if(last.layer > layer) needsSort = true;
    }
    cmds.push_back({start, count, tex, layer});
}

// ── Radial gradient quad ──────────────────────────────────────────────────────
// Triangle fan from center point — produces a true radial gradient.
// Center vertex = centerColor, ring vertices = edgeColor.
// segments controls smoothness (12 = good for most UI, 24 = premium).
void Batch::radialGradientQuad(float x, float y, float w, float h,
                                Color centerColor, Color edgeColor,
                                float cornerRadius, int layer, int segments) {
    float cx = x + w * 0.5f;
    float cy = y + h * 0.5f;
    float rx = w * 0.5f;   // x-radius
    float ry = h * 0.5f;   // y-radius

    // Pre-build all ring vertices
    const int maxSeg = 32;
    if(segments > maxSeg) segments = maxSeg;
    if(segments < 4)      segments = 4;

    float ringX[maxSeg+1], ringY[maxSeg+1];
    for(int i = 0; i <= segments; i++) {
        float t  = (float)i / (float)segments;
        float a  = t * 6.28318530f;  // 0 → 2π
        ringX[i] = cx + cosf(a) * rx;
        ringY[i] = cy + sinf(a) * ry;
    }

    // Each segment = 1 triangle (center + two consecutive ring points)
    // Total: segments * 3 vertices
    int needed = segments * 3;
    if(vertCount + needed > MAX_VERTS) flush();

    int start = vertCount;
    float hw = rx, hh = ry;

    for(int i = 0; i < segments; i++) {
        // Center vertex
        verts[vertCount++] = {
            cx + globalOffsetX, cy,
            0.5f, 0.5f,       // UV center
            0.f, 0.f,         // local pos
            hw, hh,
            centerColor.r, centerColor.g, centerColor.b, centerColor.a,
            MODE_SOLID, 0.f
        };
        // Ring vertex i
        float lx0 = ringX[i] - cx, ly0 = ringY[i] - cy;
        verts[vertCount++] = {
            ringX[i] + globalOffsetX, ringY[i],
            0.f, 0.f,
            lx0, ly0,
            hw, hh,
            edgeColor.r, edgeColor.g, edgeColor.b, edgeColor.a,
            MODE_SOLID, 0.f
        };
        // Ring vertex i+1
        float lx1 = ringX[i+1] - cx, ly1 = ringY[i+1] - cy;
        verts[vertCount++] = {
            ringX[i+1] + globalOffsetX, ringY[i+1],
            0.f, 0.f,
            lx1, ly1,
            hw, hh,
            edgeColor.r, edgeColor.g, edgeColor.b, edgeColor.a,
            MODE_SOLID, 0.f
        };
    }

    if(!cmds.empty()) {
        DrawCmd& last = cmds.back();
        if(last.tex == 0 && last.layer == layer) {
            last.vertCount += needed;
            return;
        }
        if(last.layer > layer) needsSort = true;
    }
    cmds.push_back({start, needed, 0, layer});
}

// ── Angular gradient quad ─────────────────────────────────────────────────────
// N thin triangles rotating around center, each colored by angle.
// Approximates CSS conic-gradient.
void Batch::angularGradientQuad(float x, float y, float w, float h,
                                  Color fromColor, Color toColor,
                                  float startAngle, int layer, int segments) {
    float cx = x + w * 0.5f;
    float cy = y + h * 0.5f;
    float rx = w * 0.5f;
    float ry = h * 0.5f;

    const int maxSeg = 36;
    if(segments > maxSeg) segments = maxSeg;
    if(segments < 6)      segments = 6;

    int needed = segments * 3;
    if(vertCount + needed > MAX_VERTS) flush();

    int   start = vertCount;
    float hw = rx, hh = ry;
    float startRad = startAngle * 3.14159265f / 180.f;

    for(int i = 0; i < segments; i++) {
        float t0 = (float)i       / (float)segments;
        float t1 = (float)(i + 1) / (float)segments;
        float a0 = startRad + t0 * 6.28318530f;
        float a1 = startRad + t1 * 6.28318530f;

        Color c0 = fromColor.lerp(toColor, t0);
        Color c1 = fromColor.lerp(toColor, t1);

        // Center (mid-color between c0 and c1)
        Color cm = c0.lerp(c1, 0.5f);

        auto addV = [&](float px, float py, Color c) {
            verts[vertCount++] = {
                px + globalOffsetX, py, 0,0, px-cx, py-cy, hw,hh,
                c.r,c.g,c.b,c.a, MODE_SOLID, 0
            };
        };

        addV(cx, cy, cm);
        addV(cx + cosf(a0)*rx, cy + sinf(a0)*ry, c0);
        addV(cx + cosf(a1)*rx, cy + sinf(a1)*ry, c1);
    }

    if(!cmds.empty()) {
        DrawCmd& last = cmds.back();
        if(last.tex == 0 && last.layer == layer) {
            last.vertCount += needed;
            return;
        }
        if(last.layer > layer) needsSort = true;
    }
    cmds.push_back({start, needed, 0, layer});
}

// ── Batch::shadowQuad ─────────────────────────────────────────────────────────
// Draws a soft shadow for a view.
//
// Key design:
//   • The QUAD on screen is expanded by 'blur' on every side so there is room
//     for the fade.  Its centre coincides with the view centre + shadow offset.
//   • Each vertex carries:
//       lx, ly   = local position relative to the EXPANDED quad centre.
//       hw, hh   = ORIGINAL view half-size   ← tells the SDF where the edge is.
//       radius   = ORIGINAL corner radius    ← the SDF shape matches the view.
//       u (UV.x) = blur spread in pixels     ← controls how fast alpha drops.
//   • The fragment shader (MODE_SHADOW) reads these to compute:
//       d     = SDF distance from the original view edge
//       alpha = 1 - smoothstep(0, blur, d)
//     → full opacity at the view edge, zero at one blur-radius outside.
void Batch::shadowQuad(float vx, float vy, float vw, float vh,
                        float sdx, float sdy, float blur,
                        Color c, float cornerRadius, int layer)
{
    if(vertCount + 6 > MAX_VERTS) flush();

    float pad = blur;                  // expansion on each side
    float qx  = vx + sdx - pad;       // expanded quad top-left
    float qy  = vy + sdy - pad;
    float qw  = vw + pad * 2.f;
    float qh  = vh + pad * 2.f;

    // Original view half-size — used as vHalfSize in the shader SDF.
    float hw_orig = vw * 0.5f;
    float hh_orig = vh * 0.5f;

    // Local-pos offsets of the expanded quad corners (relative to its centre).
    // Expanded quad centre = (vx + sdx + hw_orig, vy + sdy + hh_orig).
    float hw_q = qw * 0.5f;   // = hw_orig + pad
    float hh_q = qh * 0.5f;   // = hh_orig + pad

    // All six vertices share the same u = blur (constant across quad).
    auto makeV = [&](float wx, float wy, float lx, float ly) -> Vertex {
        Vertex v{};
        v.x      = wx + globalOffsetX;
        v.y      = wy;
        v.u      = blur;     // blur encoded in U channel; shader reads vUV.x
        v.v      = 0.f;
        v.lx     = lx;
        v.ly     = ly;
        v.hw     = hw_orig;  // ORIGINAL half-size for SDF — not expanded quad
        v.hh     = hh_orig;
        v.r = c.r; v.g = c.g; v.b = c.b; v.a = c.a;
        v.mode   = MODE_SHADOW;
        v.radius = cornerRadius; // ORIGINAL corner radius — not cornerRadius+blur
        return v;
    };

    // Two triangles, same winding as Batch::quad
    int start = vertCount;
    verts[vertCount++] = makeV(qx,      qy,      -hw_q, -hh_q); // TL
    verts[vertCount++] = makeV(qx + qw, qy,       hw_q, -hh_q); // TR
    verts[vertCount++] = makeV(qx,      qy + qh, -hw_q,  hh_q); // BL
    verts[vertCount++] = makeV(qx + qw, qy,       hw_q, -hh_q); // TR (2nd tri)
    verts[vertCount++] = makeV(qx + qw, qy + qh,  hw_q,  hh_q); // BR
    verts[vertCount++] = makeV(qx,      qy + qh, -hw_q,  hh_q); // BL

    if(!cmds.empty()) {
        DrawCmd& last = cmds.back();
        if(last.tex == 0 && last.layer == layer) {
            last.vertCount += 6;
            return;
        }
        if(last.layer > layer) needsSort = true;
    }
    cmds.push_back({start, 6, 0, layer});
}


// ── Outline (stroke) quad ─────────────────────────────────────────────────────
void Batch::strokeQuad(float vx, float vy, float vw, float vh,
                       float strokeW, Color c, float cornerRadius, int layer)
{
    if(vertCount + 6 > MAX_VERTS) flush();
    const float hw = vw * 0.5f, hh = vh * 0.5f;
    auto makeV = [&](float wx, float wy, float lx, float ly) -> Vertex {
        Vertex v{};
        v.x = wx + globalOffsetX; v.y = wy;
        v.u = strokeW; v.v = 0.f;
        v.lx = lx; v.ly = ly; v.hw = hw; v.hh = hh;
        v.r = c.r; v.g = c.g; v.b = c.b; v.a = c.a;
        v.mode = MODE_RING; v.radius = cornerRadius;
        return v;
    };
    int start = vertCount;
    verts[vertCount++] = makeV(vx,      vy,      -hw, -hh);
    verts[vertCount++] = makeV(vx + vw, vy,       hw, -hh);
    verts[vertCount++] = makeV(vx,      vy + vh, -hw,  hh);
    verts[vertCount++] = makeV(vx + vw, vy,       hw, -hh);
    verts[vertCount++] = makeV(vx + vw, vy + vh,  hw,  hh);
    verts[vertCount++] = makeV(vx,      vy + vh, -hw,  hh);
    if(!cmds.empty()) {
        DrawCmd& last = cmds.back();
        if(last.tex == 0 && last.layer == layer) { last.vertCount += 6; return; }
        if(last.layer > layer) needsSort = true;
    }
    cmds.push_back({start, 6, 0, layer});
}
