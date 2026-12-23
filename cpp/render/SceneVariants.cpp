// =============================================================================
// render/SceneVariants.cpp  -  compile-time variants of the scene shader + the uniform mirror that feeds them
// =============================================================================
#define UNIFORM_MIRROR_IMPL            // this file talks to the real GL functions
#include "render/UniformMirror.h"
#include "render/SceneVariants.h"
#include "render/ShaderSource.h"
#include "render/RenderInternal.h"
#include <string>
#include <string.h>

namespace {

// Uniform locations tracked. A GL location is NOT a small index: the scene program's uBones[216] array alone occupies 216 consecutive
// locations, so the uniforms declared after it sit above 256 - with the old limit of 256 they were silently never replayed on the variants
// (the lean programs then lit everything black). 2048 covers any driver's numbering; a uniform beyond it is reported, not ignored.
const int kMaxLoc = 2048;
int       gMaxLoc = 0;                  // highest location recorded so far (bounds the replay loop)

struct Rec { int kind = 0; float v[16] = {}; unsigned ver = 0; };   // kind: 1 f1, 2 i1, 3 f2, 4 f3, 5 f4, 6 mat4
Rec      gRec[kMaxLoc];
unsigned gVersion = 0;
GLuint   gMaster = 0;               // the full scene program: its writes are recorded
GLuint   gCur = 0;                  // the program made current through UniformMirror::use

struct Var {
    SceneVariant d;
    GLint    map[kMaxLoc];          // master uniform location -> this variant's location (-1: it has no such uniform)
    unsigned synced[kMaxLoc];       // the record version this variant last received, per master location
    Var() { for (int i = 0; i < kMaxLoc; i++) { map[i] = -1; synced[i] = 0; } d.isFull = false; }
};
Var gVar[SV_COUNT];

void rec(GLint l, int kind, const float* v, int n) {
    if (gCur != gMaster || !gMaster || l < 0 || l >= kMaxLoc) return;
    Rec& r = gRec[l];
    r.kind = kind;
    for (int i = 0; i < n; i++) r.v[i] = v[i];
    r.ver = ++gVersion;
    if (l > gMaxLoc) gMaxLoc = l;
}

// true when the full program already holds exactly this value (every write to it goes through the mirror, so the record IS the GL state)
bool unchanged(GLint l, int kind, const float* v, int n) {
    if (gCur != gMaster || !gMaster || l < 0 || l >= kMaxLoc) return false;
    const Rec& r = gRec[l];
    if (r.kind != kind) return false;
    for (int i = 0; i < n; i++) if (!(r.v[i] == v[i])) return false;      // NaN never compares equal: it is always written
    return true;
}

void apply(GLint l, const Rec& r) {
    switch (r.kind) {
    case 1: glUniform1f(l, r.v[0]); break;
    case 2: glUniform1i(l, (GLint)r.v[0]); break;
    case 3: glUniform2f(l, r.v[0], r.v[1]); break;
    case 4: glUniform3f(l, r.v[0], r.v[1], r.v[2]); break;
    case 5: glUniform4f(l, r.v[0], r.v[1], r.v[2], r.v[3]); break;
    case 6: glUniformMatrix4fv(l, 1, GL_FALSE, r.v); break;
    default: break;
    }
}

// brings `v` (the current program) up to date with everything the full program received since it last ran
void sync(Var& v) {
    for (int l = 0; l <= gMaxLoc; l++) {
        const Rec& r = gRec[l];
        if (!r.kind || r.ver <= v.synced[l]) continue;
        v.synced[l] = r.ver;
        if (v.map[l] >= 0) apply(v.map[l], r);
    }
}

} // namespace

// ── the mirror ───────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────
namespace UniformMirror {
void setMaster(GLuint prog) { gMaster = prog; for (int i = 0; i < kMaxLoc; i++) gRec[i].kind = 0; gVersion = 0; gMaxLoc = 0; }
void use(GLuint prog)       { glUseProgram(prog); gCur = prog; }
void f1(GLint l, GLfloat v)                               { const float a[1] = { v }; if (unchanged(l, 1, a, 1)) return; glUniform1f(l, v); rec(l, 1, a, 1); }
void i1(GLint l, GLint v)                                 { const float a[1] = { (float)v }; if (unchanged(l, 2, a, 1)) return; glUniform1i(l, v); rec(l, 2, a, 1); }
void f2(GLint l, GLfloat a, GLfloat b)                    { const float x[2] = { a, b }; if (unchanged(l, 3, x, 2)) return; glUniform2f(l, a, b); rec(l, 3, x, 2); }
void f3(GLint l, GLfloat a, GLfloat b, GLfloat c)         { const float x[3] = { a, b, c }; if (unchanged(l, 4, x, 3)) return; glUniform3f(l, a, b, c); rec(l, 4, x, 3); }
void f4(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d) { const float x[4] = { a, b, c, d }; if (unchanged(l, 5, x, 4)) return; glUniform4f(l, a, b, c, d); rec(l, 5, x, 4); }
void fv3(GLint l, GLsizei n, const GLfloat* p)            { if (n == 1 && p && unchanged(l, 4, p, 3)) return; glUniform3fv(l, n, p); if (n == 1 && p) rec(l, 4, p, 3); }
void fv4(GLint l, GLsizei n, const GLfloat* p)            { if (n == 1 && p && unchanged(l, 5, p, 4)) return; glUniform4fv(l, n, p); if (n == 1 && p) rec(l, 5, p, 4); }
void m4(GLint l, GLsizei n, GLboolean t, const GLfloat* p){ if (n == 1 && !t && p && unchanged(l, 6, p, 16)) return; glUniformMatrix4fv(l, n, t, p); if (n == 1 && !t && p) rec(l, 6, p, 16); }
}

// ── the variants ─────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────
void SceneVariants_reset() {
    for (int i = 0; i < SV_COUNT; i++) gVar[i] = Var();
    gMaster = 0; gCur = 0;
}

void SceneVariants_build() {
    SceneVariants_reset();
    gMaster = API_gProg;
    UniformMirror::setMaster(API_gProg);
    if (!gSettings.render.shaderVariants || !API_gProg) { LOGW("[Variants] off (render.shaderVariants = false): one shader for everything"); return; }

    // the full program's active (non-array) uniforms: name -> location
    struct U { std::string name; GLint loc; };
    std::vector<U> master;
    GLint n = 0, maxLen = 0;
    glGetProgramiv(API_gProg, GL_ACTIVE_UNIFORMS, &n);
    glGetProgramiv(API_gProg, GL_ACTIVE_UNIFORM_MAX_LENGTH, &maxLen);
    std::vector<char> buf((size_t)(maxLen > 1 ? maxLen : 64));
    for (int i = 0; i < n; i++) {
        GLsizei len = 0; GLint size = 0; GLenum type = 0;
        glGetActiveUniform(API_gProg, (GLuint)i, (GLsizei)buf.size(), &len, &size, &type, buf.data());
        if (size > 1) continue;                                           // arrays (uBones) exist only in the full program
        const GLint loc = glGetUniformLocation(API_gProg, buf.data());
        if (loc >= 0 && loc < kMaxLoc) master.push_back({ std::string(buf.data()), loc });
        else if (loc >= kMaxLoc) LOGW("[Variants] uniform %s sits at location %d (limit %d): not replayed on the variants", buf.data(), (int)loc, kMaxLoc);
    }

    struct Def { const char* vsPath; const char* fsPath; const char* name; };
    static const Def kDefs[SV_COUNT] = {
        { "", "", "scene" },                                                                                     // SV_FULL: built by RenderInit
        { "res://shaders/scene_static.vert",  "res://shaders/scene_static.frag",  "scene_static" },
        { "res://shaders/scene_foliage.vert", "res://shaders/scene_foliage.frag", "scene_foliage" },
    };
    int built = 0;
    for (int id = SV_STATIC; id < SV_COUNT; id++) {
        const std::string v = ShaderSource_load(kDefs[id].vsPath), f = ShaderSource_load(kDefs[id].fsPath);
        const GLuint p = (v.empty() || f.empty()) ? 0 : ProgramCache_getProgram(v.c_str(), f.c_str(), kDefs[id].name);
        if (!p) { LOGW("[Variants] '%s' failed to build: its meshes use the full shader", kDefs[id].name); continue; }
        Var& var = gVar[id];
        for (const U& u : master) var.map[u.loc] = glGetUniformLocation(p, u.name.c_str());
        SceneVariant& d = var.d;
        d.prog = p; d.isFull = false;
        d.locMVP = glGetUniformLocation(p, "uMVP");        d.locModel = glGetUniformLocation(p, "uModel");
        d.locTint = glGetUniformLocation(p, "uTint");      d.locAlphaCut = glGetUniformLocation(p, "uAlphaCut");
        d.locInstanced = glGetUniformLocation(p, "uInstanced");
        d.locInstPos = glGetAttribLocation(p, "aInstPos"); d.locInstRot = glGetAttribLocation(p, "aInstRot");
        if (d.locMVP < 0 || glGetUniformLocation(p, "uTex") < 0 || glGetAttribLocation(p, "aPos") != 0 || glGetAttribLocation(p, "aUV") != 2) {
            LOGW("[Variants] '%s' lacks uMVP / uTex or has unexpected attribute slots: not used", kDefs[id].name);
            var = Var();
            continue;
        }
        built++;
    }
    LOGW("[Variants] scene shader: %d variants built (static=%s foliage=%s)", built, gVar[SV_STATIC].d.prog ? "yes" : "no", gVar[SV_FOLIAGE].d.prog ? "yes" : "no");
}

const SceneVariant& SceneVariants_use(int id) {
    static SceneVariant full;
    full.prog = API_gProg; full.isFull = true;
    full.locMVP = API_loc_uMVP; full.locModel = API_loc_uModel; full.locTint = API_loc_uTint; full.locAlphaCut = gLocAlphaCut;
    full.locInstanced = gLocInstanced; full.locInstPos = gLocInstPos; full.locInstRot = gLocInstRot;
    if (id <= SV_FULL || id >= SV_COUNT || !gVar[id].d.prog) {
        if (gCur != API_gProg) UniformMirror::use(API_gProg);
        return full;
    }
    Var& v = gVar[id];
    if (gCur != v.d.prog) UniformMirror::use(v.d.prog);
    sync(v);
    return v.d;
}
