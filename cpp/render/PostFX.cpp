#include "render/PostFX.h"
#include <GLES2/gl2ext.h>
#include "render/UniformMirror.h"   // glUseProgram / glUniform* below go through the mirror, so it always knows which program is current (it must not still think a scene program is bound after the composite)
#include <EGL/egl.h>
#include <android/log.h>
#include <string>
#include <cstring>
#include <initializer_list>
#include "foundation/Profiler.h"
#include <atomic>

#define TAGP "PostFX"
#define PLOGI(...) __android_log_print(ANDROID_LOG_INFO,  TAGP, __VA_ARGS__)
#define PLOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAGP, __VA_ARGS__)

namespace PostFX {
namespace {

Settings gS;
bool   gDead   = false;      // disabled itself after a failure
bool   gActive = false;      // a scene pass is open (Begin returned true, End not yet called)
int    gW = 0, gH = 0;       // size the targets were built for (the SCENE size: screen * resolutionScale)
int    gOutW = 0, gOutH = 0; // the real screen

GLuint gSceneFBO = 0, gSceneTex = 0, gSceneDepth = 0;
struct Half { GLuint fbo = 0, tex = 0; int w = 0, h = 0; };
Half   gA, gB;               // quarter-res ping-pong targets
GLuint gVBO = 0;
GLuint gProgBright = 0, gProgBlur = 0, gProgComp = 0, gProgLean = 0;   // gProgLean: composite without bloom / chromatic aberration / grain
GLint  gBr_scene, gBr_th, gBr_knee;
GLint  gBl_tex, gBl_dir;
GLint  gCo_scene, gCo_bloom, gCo_bi, gCo_vig, gCo_ca, gCo_grain, gCo_sharp, gCo_texel, gCo_time;
GLint  gLn_scene = -1, gLn_vig = -1, gLn_sharp = -1, gLn_texel = -1;
float  gTime = 0.f;

const char* kVS =
    "attribute vec2 aPos; varying vec2 vUV;\n"
    "void main(){ vUV = aPos * 0.5 + 0.5; gl_Position = vec4(aPos, 0.0, 1.0); }\n";

// bright pass: soft-knee threshold on the (already tone-mapped) scene colour
const char* kFSBright =
    "precision mediump float; varying vec2 vUV; uniform sampler2D uScene; uniform float uTh; uniform float uKnee;\n"
    "void main(){\n"
    "  vec3 c = texture2D(uScene, vUV).rgb;\n"
    "  float l = max(c.r, max(c.g, c.b));\n"
    "  float k = clamp((l - uTh + uKnee) / (2.0 * uKnee + 0.0001), 0.0, 1.0);\n"
    "  k = k * k * (3.0 - 2.0 * k);\n"
    "  gl_FragColor = vec4(c * k, 1.0);\n"
    "}\n";

// 9-tap gaussian along uDir (in texels)
const char* kFSBlur =
    "precision mediump float; varying vec2 vUV; uniform sampler2D uTex; uniform vec2 uDir;\n"
    "void main(){\n"
    "  vec3 s = texture2D(uTex, vUV).rgb * 0.2270270270;\n"
    "  s += texture2D(uTex, vUV + uDir * 1.3846153846).rgb * 0.3162162162;\n"
    "  s += texture2D(uTex, vUV - uDir * 1.3846153846).rgb * 0.3162162162;\n"
    "  s += texture2D(uTex, vUV + uDir * 3.2307692308).rgb * 0.0702702703;\n"
    "  s += texture2D(uTex, vUV - uDir * 3.2307692308).rgb * 0.0702702703;\n"
    "  gl_FragColor = vec4(s, 1.0);\n"
    "}\n";

// composite: scene + bloom, then chromatic aberration, sharpen, vignette, grain
const char* kFSComp =
    "precision mediump float; varying vec2 vUV;\n"
    "uniform sampler2D uScene; uniform sampler2D uBloom;\n"
    "uniform float uBloomI, uVig, uCA, uGrain, uSharp, uTime; uniform vec2 uTexel;\n"
    "float hash(vec2 p){ return fract(sin(dot(p, vec2(12.9898, 78.233)) + uTime) * 43758.5453); }\n"
    "void main(){\n"
    "  vec2 d = vUV - 0.5;\n"
    "  float r2 = dot(d, d);\n"
    "  vec2 shift = d * uCA * (1.0 + r2 * 4.0);\n"
    "  vec3 c;\n"
    "  c.r = texture2D(uScene, vUV + shift).r;\n"
    "  c.g = texture2D(uScene, vUV).g;\n"
    "  c.b = texture2D(uScene, vUV - shift).b;\n"
    "  if (uSharp > 0.001) {\n"
    "    vec3 n = texture2D(uScene, vUV + vec2(uTexel.x, 0.0)).rgb + texture2D(uScene, vUV - vec2(uTexel.x, 0.0)).rgb\n"
    "           + texture2D(uScene, vUV + vec2(0.0, uTexel.y)).rgb + texture2D(uScene, vUV - vec2(0.0, uTexel.y)).rgb;\n"
    "    c += (c - n * 0.25) * uSharp;\n"
    "  }\n"
    "  c += texture2D(uBloom, vUV).rgb * uBloomI;\n"
    "  c *= 1.0 - uVig * smoothstep(0.18, 0.62, r2 * 1.6);\n"
    "  c += (hash(vUV * 1000.0) - 0.5) * uGrain;\n"
    "  gl_FragColor = vec4(max(c, 0.0), 1.0);\n"
    "}\n";

// The common case (no bloom, no chromatic aberration, no grain): the composite of that case alone. The full program reads the scene 3x for
// chromatic aberration, samples the bloom texture and runs a sin() hash per pixel even when all three are off; at full resolution that is
// 3-4 extra fetches and a transcendental per pixel. This one does one fetch (+4 neighbours only while sharpen is on) and the vignette.
const char* kFSCompLean =
    "precision mediump float; varying vec2 vUV;\n"
    "uniform sampler2D uScene; uniform float uVig, uSharp; uniform vec2 uTexel;\n"
    "void main(){\n"
    "  vec3 c = texture2D(uScene, vUV).rgb;\n"
    "  if (uSharp > 0.001) {\n"
    "    vec3 n = texture2D(uScene, vUV + vec2(uTexel.x, 0.0)).rgb + texture2D(uScene, vUV - vec2(uTexel.x, 0.0)).rgb\n"
    "           + texture2D(uScene, vUV + vec2(0.0, uTexel.y)).rgb + texture2D(uScene, vUV - vec2(0.0, uTexel.y)).rgb;\n"
    "    c += (c - n * 0.25) * uSharp;\n"
    "  }\n"
    "  vec2 d = vUV - 0.5;\n"
    "  c *= 1.0 - uVig * smoothstep(0.18, 0.62, dot(d, d) * 1.6);\n"
    "  gl_FragColor = vec4(max(c, 0.0), 1.0);\n"
    "}\n";

GLuint compile(GLenum type, const char* src, const char* what) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[512]; glGetShaderInfoLog(s, sizeof log, nullptr, log); PLOGE("%s shader failed: %s", what, log); glDeleteShader(s); return 0; }
    return s;
}
GLuint linkProg(const char* fs, const char* what) {
    GLuint v = compile(GL_VERTEX_SHADER, kVS, "vertex"), f = compile(GL_FRAGMENT_SHADER, fs, what);
    if (!v || !f) { if (v) glDeleteShader(v); if (f) glDeleteShader(f); return 0; }
    GLuint p = glCreateProgram();
    glAttachShader(p, v); glAttachShader(p, f);
    glBindAttribLocation(p, 0, "aPos");
    glLinkProgram(p);
    glDeleteShader(v); glDeleteShader(f);
    GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) { char log[512]; glGetProgramInfoLog(p, sizeof log, nullptr, log); PLOGE("%s link failed: %s", what, log); glDeleteProgram(p); return 0; }
    return p;
}

void fail(const char* why) {
    PLOGE("disabled: %s (the game renders without post effects)", why);
    gDead = true;
    gActive = false;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

GLuint makeTex(int w, int h) {
    GLuint t; glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    Prof::registerTexture(t, w, h, 4, false);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

void freeTargets() {
    if (gSceneFBO)   { glDeleteFramebuffers(1, &gSceneFBO);  gSceneFBO = 0; }
    if (gSceneTex)   { glDeleteTextures(1, &gSceneTex);      gSceneTex = 0; }
    if (gSceneDepth) { glDeleteRenderbuffers(1, &gSceneDepth); gSceneDepth = 0; }
    for (Half* h : {&gA, &gB}) {
        if (h->fbo) glDeleteFramebuffers(1, &h->fbo);
        if (h->tex) glDeleteTextures(1, &h->tex);
        *h = Half();
    }
    gW = gH = 0;
}

bool buildHalf(Half& h, int w, int h2) {
    h.w = w; h.h = h2;
    h.tex = makeTex(w, h2);
    glGenFramebuffers(1, &h.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, h.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, h.tex, 0);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

bool buildTargets(int w, int h) {
    freeTargets();
    gSceneTex = makeTex(w, h);
    glGenFramebuffers(1, &gSceneFBO);
    glBindFramebuffer(GL_FRAMEBUFFER, gSceneFBO);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gSceneTex, 0);
    // depth: try 24-bit first (matches the default framebuffer; avoids z-fighting at the far plane), fall back to 16
    glGenRenderbuffers(1, &gSceneDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, gSceneDepth);
    bool ok = false;
    for (GLenum fmt : {(GLenum)0x81A6 /*GL_DEPTH_COMPONENT24*/, (GLenum)GL_DEPTH_COMPONENT16}) {
        glRenderbufferStorage(GL_RENDERBUFFER, fmt, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, gSceneDepth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) { ok = true; break; }
    }
    if (!ok) { glBindFramebuffer(GL_FRAMEBUFFER, 0); return false; }
    int qw = w / 4 > 1 ? w / 4 : 1, qh = h / 4 > 1 ? h / 4 : 1;
    if (!buildHalf(gA, qw, qh) || !buildHalf(gB, qw, qh)) { glBindFramebuffer(GL_FRAMEBUFFER, 0); return false; }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    gW = w; gH = h;
    PLOGI("scene target %dx%d, bloom targets %dx%d", w, h, qw, qh);
    return true;
}

bool buildShaders() {
    gProgBright = linkProg(kFSBright, "bright");
    gProgBlur   = linkProg(kFSBlur,   "blur");
    gProgComp   = linkProg(kFSComp,   "composite");
    if (!gProgBright || !gProgBlur || !gProgComp) return false;
    gProgLean = linkProg(kFSCompLean, "composite-lean");                 // optional: without it the full composite is always used
    if (gProgLean) {
        gLn_scene = glGetUniformLocation(gProgLean, "uScene"); gLn_vig = glGetUniformLocation(gProgLean, "uVig");
        gLn_sharp = glGetUniformLocation(gProgLean, "uSharp"); gLn_texel = glGetUniformLocation(gProgLean, "uTexel");
    }
    gBr_scene = glGetUniformLocation(gProgBright, "uScene"); gBr_th = glGetUniformLocation(gProgBright, "uTh"); gBr_knee = glGetUniformLocation(gProgBright, "uKnee");
    gBl_tex = glGetUniformLocation(gProgBlur, "uTex"); gBl_dir = glGetUniformLocation(gProgBlur, "uDir");
    gCo_scene = glGetUniformLocation(gProgComp, "uScene"); gCo_bloom = glGetUniformLocation(gProgComp, "uBloom");
    gCo_bi = glGetUniformLocation(gProgComp, "uBloomI"); gCo_vig = glGetUniformLocation(gProgComp, "uVig");
    gCo_ca = glGetUniformLocation(gProgComp, "uCA"); gCo_grain = glGetUniformLocation(gProgComp, "uGrain");
    gCo_sharp = glGetUniformLocation(gProgComp, "uSharp"); gCo_texel = glGetUniformLocation(gProgComp, "uTexel");
    gCo_time = glGetUniformLocation(gProgComp, "uTime");
    static const float tri[] = { -1.f, -1.f,  3.f, -1.f,  -1.f, 3.f };   // one oversized triangle covers the screen
    glGenBuffers(1, &gVBO);
    glBindBuffer(GL_ARRAY_BUFFER, gVBO);
    glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void drawTri() {
    glBindBuffer(GL_ARRAY_BUFFER, gVBO);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    (Prof::countDraw(GL_TRIANGLES, 3), glDrawArrays(GL_TRIANGLES, 0, 3));
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

std::atomic<bool> gBypass{false};     // Debug panel: draw straight to the screen, no scene target, no composite

bool anyEffect() {
    return gS.bloom || gS.vignette > 0.001f || gS.chromatic > 0.00001f || gS.grain > 0.0005f || gS.sharpen > 0.001f
        || gS.resolutionScale < 0.98f;
}

} // namespace

Settings& Get() { return gS; }
void SetBypass(bool on) { gBypass.store(on, std::memory_order_relaxed); }
bool Bypassed() { return gBypass.load(std::memory_order_relaxed); }
bool Available() { return !gDead; }
GLuint MainFB() { return gActive ? gSceneFBO : 0; }
int SceneW() { return gActive ? gW : 0; }
int SceneH() { return gActive ? gH : 0; }

void OnContextLost() {
    // the GL names are already invalid — just forget them (deleting would hit unrelated objects)
    gSceneFBO = gSceneTex = gSceneDepth = 0; gA = Half(); gB = Half();
    gVBO = gProgBright = gProgBlur = gProgComp = gProgLean = 0;
    gW = gH = 0; gActive = false;
}

bool Begin(int w, int h) {
    gActive = false;
    if (gDead || gBypass.load(std::memory_order_relaxed) || !anyEffect() || w < 16 || h < 16) return false;
    if (!gProgComp && !buildShaders()) { fail("shader build failed"); return false; }
    gOutW = w; gOutH = h;
    float sc = gS.resolutionScale; if (sc < 0.4f) sc = 0.4f; if (sc > 1.f) sc = 1.f;
    const int sw = (int)(w * sc) & ~1, sh = (int)(h * sc) & ~1;      // the 3D scene is drawn at this size
    if (sw != gW || sh != gH) {
        if (!buildTargets(sw, sh)) { freeTargets(); fail("framebuffer incomplete"); return false; }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, gSceneFBO);
    gActive = true;
    return true;
}

void End() {
    if (!gActive) return;
    gActive = false;                                  // from here MainFB() is 0 again
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_FALSE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gTime += 0.0167f; if (gTime > 100.f) gTime = 0.f;

    GLuint bloomTex = 0;
    if (gS.bloom && gS.bloomIntensity > 0.001f) {
        // 1) bright pass: scene -> A (quarter res)
        glBindFramebuffer(GL_FRAMEBUFFER, gA.fbo); glViewport(0, 0, gA.w, gA.h);
        glUseProgram(gProgBright);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gSceneTex); glUniform1i(gBr_scene, 0);
        glUniform1f(gBr_th, gS.bloomThreshold); glUniform1f(gBr_knee, gS.bloomSoftKnee);
        drawTri();
        // 2) two blur iterations (H then V), ping-pong A <-> B; the second iteration widens the glow
        glUseProgram(gProgBlur); glUniform1i(gBl_tex, 0);
        for (int it = 0; it < 2; it++) {
            float spread = gS.bloomRadius * (it == 0 ? 1.0f : 1.8f);
            glBindFramebuffer(GL_FRAMEBUFFER, gB.fbo); glViewport(0, 0, gB.w, gB.h);
            glBindTexture(GL_TEXTURE_2D, gA.tex);
            glUniform2f(gBl_dir, spread / gA.w, 0.f);
            drawTri();
            glBindFramebuffer(GL_FRAMEBUFFER, gA.fbo); glViewport(0, 0, gA.w, gA.h);
            glBindTexture(GL_TEXTURE_2D, gB.tex);
            glUniform2f(gBl_dir, 0.f, spread / gA.h);
            drawTri();
        }
        bloomTex = gA.tex;
    }

    // The scene's depth is never read again: tell a tile-based GPU not to write it back to memory (saves a full-frame depth store).
    // glInvalidateFramebuffer is ES 3.0 core: looked up once, skipped on an ES 2 context.
    {
        typedef void (*PfnInvalidate)(GLenum, GLsizei, const GLenum*);
        static PfnInvalidate sInvalidate = nullptr;
        static bool sLooked = false;
        if (!sLooked) {
            sLooked = true;
            const char* v = (const char*)glGetString(GL_VERSION);
            if (v && strstr(v, "OpenGL ES 3")) sInvalidate = (PfnInvalidate)eglGetProcAddress("glInvalidateFramebuffer");
        }
        if (sInvalidate && gSceneFBO) {
            const GLenum att[1] = { GL_DEPTH_ATTACHMENT };
            glBindFramebuffer(GL_FRAMEBUFFER, gSceneFBO);
            sInvalidate(GL_FRAMEBUFFER, 1, att);
        }
    }

    // 3) composite to the real screen
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, gOutW, gOutH);                    // full screen: the scene texture is upscaled (LINEAR)
    const bool lean = gProgLean && !bloomTex && gS.chromatic <= 0.00001f && gS.grain <= 0.0005f;
    if (lean) {
        glUseProgram(gProgLean);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gSceneTex); glUniform1i(gLn_scene, 0);
        glUniform1f(gLn_vig, gS.vignette); glUniform1f(gLn_sharp, gS.sharpen);
        glUniform2f(gLn_texel, 1.f / gW, 1.f / gH);
    } else {
    glUseProgram(gProgComp);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, gSceneTex); glUniform1i(gCo_scene, 0);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, bloomTex ? bloomTex : gSceneTex); glUniform1i(gCo_bloom, 1);
    glUniform1f(gCo_bi, bloomTex ? gS.bloomIntensity : 0.f);
    glUniform1f(gCo_vig, gS.vignette); glUniform1f(gCo_ca, gS.chromatic);
    glUniform1f(gCo_grain, gS.grain);  glUniform1f(gCo_sharp, gS.sharpen);
    glUniform2f(gCo_texel, 1.f / gW, 1.f / gH); glUniform1f(gCo_time, gTime);
    }
    drawTri();
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}

} // namespace PostFX
