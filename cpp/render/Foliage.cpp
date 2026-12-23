// =============================================================================
// render/Foliage.cpp  -  Instanced vegetation (GPU instancing)
// (shared state: RenderInternal.h, public API: RenderAPI.h, settings: engine_config.toml [Foliage])
// =============================================================================
// A static node whose model is vegetation (an alpha-tested material, or a name from the nature kit), that stands upright (yaw only) and has a
// uniform scale is NOT baked into the static chunks. It becomes an INSTANCE of its model:
//   * one vertex buffer per model (plus a simplified copy for the distance) instead of one copy of the vertices per placed object;
//   * per-instance culling every frame: frustum, a draw limit by size class (grass < plants < trees), the projected size;
//   * distance density: beyond fullDistance the share of instances kept falls to minDensity at the draw limit (deterministic per instance,
//     so nothing flickers);
//   * one instanced draw per (model, part, near / far): the vertex shader places each instance from (position, scale, sin / cos of the yaw);
//   * no shadow from small plants; tall models (trees) cast theirs from very coarse "shadow-only" chunks drawn in the shadow pass (StaticBatch.shadowOnly).
// It needs GL_EXT_instanced_arrays / ANGLE_instanced_arrays or an ES 3 context; without it Foliage_tryAdd refuses and everything is baked as before.
#include "render/RenderInternal.h"
#include "render/SceneVariants.h"
#include "foundation/Profiler.h"
#include <EGL/egl.h>
#include <map>
#include <utility>
#include <vector>

namespace {

struct Inst {
    float x, y, z, s, sn, cs;      // placement: position, uniform scale, sin / cos of the yaw
    float bx, by, bz, br;          // world bounding sphere
    float rank;                    // [0,1): the instance is kept while rank < the density at its distance
};

struct LodPart { int start, count; };

struct Type {
    int   mesh = -1;
    float cx = 0, cy = 0, cz = 0, radius = 0;     // model-space bounding sphere
    float height = 0;                              // model-space height (aabb y extent)
    std::vector<GPUVert> lodVerts;                 // CPU copy of the simplified model until Foliage_finish uploads it
    LodPart lodParts[MAX_MESH_PARTS] = {};
    GLuint lodVbo = 0;
    std::vector<Inst> inst;
};

std::vector<Type> gTypes;
int   gTypeOfMesh[MAX_MESHES];
bool  gTypeOfMeshInit = false;
unsigned gCounter = 0;
std::map<std::pair<int,int>, std::vector<GPUVert>> gShadowBuckets;   // shadow-only chunks being collected (cell x, cell z)
GLuint gInstVbo = 0;

// ── GL entry points ──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────
typedef void (*PFN_AttribDivisor)(GLuint, GLuint);
typedef void (*PFN_DrawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei);
PFN_AttribDivisor       fnDivisor = nullptr;
PFN_DrawArraysInstanced fnDrawInst = nullptr;
bool gProbed = false, gSupported = false;

bool hasExtension(const char* exts, const char* name) { return exts && strstr(exts, name) != nullptr; }

bool probeInstancing() {
    if (gProbed) return gSupported;
    gProbed = true;
    const char* ver  = (const char*)glGetString(GL_VERSION);
    const char* exts = (const char*)glGetString(GL_EXTENSIONS);
    const bool es3 = ver && strstr(ver, "OpenGL ES 3") != nullptr;
    const char* divNames[]  = { "glVertexAttribDivisor",  "glVertexAttribDivisorEXT",  "glVertexAttribDivisorANGLE" };
    const char* drawNames[] = { "glDrawArraysInstanced",  "glDrawArraysInstancedEXT",  "glDrawArraysInstancedANGLE" };
    const bool ext = hasExtension(exts, "GL_EXT_instanced_arrays") || hasExtension(exts, "GL_ANGLE_instanced_arrays");
    if (es3 || ext) {
        for (const char* n : divNames)  { if (!fnDivisor)  fnDivisor  = (PFN_AttribDivisor)eglGetProcAddress(n); }
        for (const char* n : drawNames) { if (!fnDrawInst) fnDrawInst = (PFN_DrawArraysInstanced)eglGetProcAddress(n); }
    }
    gSupported = fnDivisor && fnDrawInst && gLocInstPos >= 0 && gLocInstRot >= 0 && gLocInstanced >= 0;
    LOGW("[Foliage] GPU instancing %s (es3=%d ext=%d divisor=%d draw=%d inputs=%d/%d/%d)", gSupported ? "available" : "NOT available",
         (int)es3, (int)ext, fnDivisor != nullptr, fnDrawInst != nullptr, (int)gLocInstPos, (int)gLocInstRot, (int)gLocInstanced);
    return gSupported;
}

// The nature kit's vegetation by model file name (a material without an alpha cut still counts): trees, bushes, grass, plants, flowers, mushrooms, pebbles.
bool vegetationName(const char* file) {
    static const char* kNames[] = { "Pine", "Tree", "Bush", "Grass", "Fern", "Plant", "Flower", "Clover", "Mushroom", "Petal", "Pebble" };
    if (!file) return false;
    for (const char* n : kNames) if (strstr(file, n)) return true;
    return false;
}

bool isVegetation(const Mesh* m) {
    for (int i = 0; i < m->matCount; i++) if (m->mats[i].alphaCut > 0.f) return true;
    return vegetationName(m->file);
}

// One Type per model: bounds and the simplified copy (built from the CPU vertices, which are still there during the bake).
int typeFor(int mi);
}
bool Foliage_isVegetation(const Mesh* m) { return isVegetation(m); }
namespace {
int typeFor(int mi) {
    if (!gTypeOfMeshInit) { for (int i = 0; i < MAX_MESHES; i++) gTypeOfMesh[i] = -1; gTypeOfMeshInit = true; }
    if (gTypeOfMesh[mi] >= 0) return gTypeOfMesh[mi];
    Mesh* m = &gMeshes[mi];
    Type t;
    t.mesh = mi;
    t.cx = (m->aabbMin.x + m->aabbMax.x) * .5f; t.cy = (m->aabbMin.y + m->aabbMax.y) * .5f; t.cz = (m->aabbMin.z + m->aabbMax.z) * .5f;
    const float ex = m->aabbMax.x - m->aabbMin.x, ey = m->aabbMax.y - m->aabbMin.y, ez = m->aabbMax.z - m->aabbMin.z;
    t.radius = 0.5f * sqrtf(ex * ex + ey * ey + ez * ez) + 0.05f;
    t.height = ey;
    // simplified copy, part by part (each part keeps its own range so it can be drawn with its own texture): the cluster cell grows with the model
    float cell = gSettings.render.lodCell * fminf(fmaxf(t.radius * 0.5f, 1.f), 2.5f);
    if (cell < 0.05f) cell = 0.05f;
    std::vector<GPUVert> tmp;
    for (int pi = 0; pi < m->partCount && pi < MAX_MESH_PARTS; pi++) {
        const MeshPart& mp = m->parts[pi];
        LodPart lp = { (int)t.lodVerts.size(), 0 };
        const int n = mp.count - mp.count % 3;
        int ln = n > 0 ? Batch_buildLod(m->cpuVerts + mp.start, n, cell, tmp) : 0;
        if (ln <= 0 || ln * 4 < n) {            // collapsed (or nearly): keep the original part, a vanishing plant is worse than a heavy one
            t.lodVerts.insert(t.lodVerts.end(), m->cpuVerts + mp.start, m->cpuVerts + mp.start + n);
            lp.count = n;
        } else {
            t.lodVerts.insert(t.lodVerts.end(), tmp.begin(), tmp.begin() + ln);
            lp.count = ln;
        }
        t.lodParts[pi] = lp;
    }
    gTypes.push_back(std::move(t));
    gTypeOfMesh[mi] = (int)gTypes.size() - 1;
    return gTypeOfMesh[mi];
}

GLuint uploadVerts(const GPUVert* v, int n) {
    GLuint vbo; glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, n * (int)sizeof(GPUVert), v, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return vbo;
}

} // namespace

// ── registration (bake time) ─────────────────────────────────────────────────────────────────────────────────────────────────────────────────
void Foliage_reset() {
    gTypes.clear();
    gTypeOfMeshInit = false;
    gShadowBuckets.clear();
    gCounter = 0;
}

bool Foliage_tryAdd(Node3D* e, int mi, const float* M) {
    const auto& cfg = gSettings.foliage;
    if (!cfg.enabled || !cfg.instancing || !e || mi < 0 || mi >= gMeshCount) return false;
    if (!probeInstancing()) return false;
    Mesh* m = &gMeshes[mi];
    if (!m->cpuVerts || !m->vbo || m->dynVBO || m->skinVerts || !isVegetation(m)) return false;
    // upright, uniformly scaled: the model matrix is  s * [ cs 0 sn | 0 1 0 | -sn 0 cs ]  plus the translation
    const float s = e->transform.scale.x;
    if (s <= 1e-4f || fabsf(e->transform.scale.y - s) > 1e-3f * s || fabsf(e->transform.scale.z - s) > 1e-3f * s) return false;
    const float tol = 1e-3f * s;
    if (fabsf(M[5] - s) > tol || fabsf(M[1]) > tol || fabsf(M[4]) > tol || fabsf(M[6]) > tol || fabsf(M[9]) > tol) return false;
    if (fabsf(M[0] - M[10]) > tol || fabsf(M[2] + M[8]) > tol) return false;
    const float cs = M[0] / s, sn = M[8] / s;

    const int ti = typeFor(mi);
    Type& t = gTypes[(size_t)ti];
    Inst in;
    in.x = M[12]; in.y = M[13]; in.z = M[14]; in.s = s; in.sn = sn; in.cs = cs;
    in.bx = in.x + s * (cs * t.cx + sn * t.cz);
    in.by = in.y + s * t.cy;
    in.bz = in.z + s * (-sn * t.cx + cs * t.cz);
    in.br = s * t.radius;
    gCounter++;
    in.rank = fmodf((float)gCounter * 0.6180339887f, 1.f);      // golden-ratio sequence: an even spread of ranks
    t.inst.push_back(in);

    // tall models also cast a (very coarse) shadow: their simplified triangles go into shadow-only chunks (grouped by 16 m cell)
    if (cfg.shadows && t.height * s >= cfg.shadowMinHeight && !t.lodVerts.empty()) {
        std::vector<GPUVert>& b = gShadowBuckets[std::make_pair((int)floorf(in.x / 16.f), (int)floorf(in.z / 16.f))];
        for (const GPUVert& g : t.lodVerts) {
            GPUVert w = g;
            w.x = M[0] * g.x + M[4] * g.y + M[8]  * g.z + M[12];
            w.y = M[1] * g.x + M[5] * g.y + M[9]  * g.z + M[13];
            w.z = M[2] * g.x + M[6] * g.y + M[10] * g.z + M[14];
            b.push_back(w);
        }
    }
    return true;
}

void Foliage_finish() {
    int inst = 0, lodTris = 0;
    for (Type& t : gTypes) {
        if (!t.lodVerts.empty()) { t.lodVbo = uploadVerts(t.lodVerts.data(), (int)t.lodVerts.size()); lodTris += (int)t.lodVerts.size() / 3; }
        std::vector<GPUVert>().swap(t.lodVerts);
        inst += (int)t.inst.size();
    }
    int shadowChunks = 0, shadowVerts = 0;
    for (auto& kv : gShadowBuckets) {
        std::vector<GPUVert>& v = kv.second; const int n = (int)v.size() - (int)v.size() % 3;
        if (n <= 0) continue;
        if (gBatchCount >= MAX_BATCHES) { LOGW("[Foliage] MAX_BATCHES reached: shadow-only chunks dropped"); break; }
        float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
        for (int i = 0; i < n; i++) {
            mn[0] = fminf(mn[0], v[i].x); mn[1] = fminf(mn[1], v[i].y); mn[2] = fminf(mn[2], v[i].z);
            mx[0] = fmaxf(mx[0], v[i].x); mx[1] = fmaxf(mx[1], v[i].y); mx[2] = fmaxf(mx[2], v[i].z);
        }
        StaticBatch b = {};
        b.vbo = uploadVerts(v.data(), n); b.vertCount = n; b.shadowOnly = true;
        b.cx = (mn[0] + mx[0]) * .5f; b.cy = (mn[1] + mx[1]) * .5f; b.cz = (mn[2] + mx[2]) * .5f;
        const float ex = mx[0] - mn[0], ey = mx[1] - mn[1], ez = mx[2] - mn[2];
        b.radius = 0.5f * sqrtf(ex * ex + ey * ey + ez * ez) + 0.1f;
        gBatches[gBatchCount++] = b;
        shadowChunks++; shadowVerts += n;
    }
    gShadowBuckets.clear();
    LOGW("[Foliage] %d instances of %d models (%d triangles in the simplified copies); %d shadow-only chunks, %d vertices",
         inst, (int)gTypes.size(), lodTris, shadowChunks, shadowVerts);
}

void Foliage_clear() {
    for (Type& t : gTypes) if (t.lodVbo) glDeleteBuffers(1, &t.lodVbo);
    if (gInstVbo) { glDeleteBuffers(1, &gInstVbo); gInstVbo = 0; }
    Foliage_reset();
}

// ── drawing ──────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────────
void API_drawFoliage(const float* VP, const FrustumPlane* frustum, float camX, float camY, float camZ) {
    if (gTypes.empty() || !gSupported) return;
    const auto& cfg = gSettings.foliage;
    if (!cfg.enabled || !cfg.instancing) return;

    const SceneVariant& sv = SceneVariants_use(SV_FOLIAGE);      // the foliage shader (alpha test first, no specular, world-space vertices); the full one if it is not built
    if (sv.locInstanced < 0 || sv.locInstPos < 0 || sv.locInstRot < 0) { SceneVariants_use(SV_FULL); return; }
    float I[16]; matIdentity(I);
    if (sv.locMVP >= 0)   glUniformMatrix4fv(sv.locMVP,   1, GL_FALSE, VP);       // the instance shader places the vertices in WORLD space: uMVP = view-projection
    if (sv.locModel >= 0) glUniformMatrix4fv(sv.locModel, 1, GL_FALSE, I);        // (the variant has no uModel at all; the full program has one: identity)
    if (sv.locTint >= 0)  glUniform4f(sv.locTint, 0, 0, 0, 0);
    glUniform1f(sv.locInstanced, 1.f);
    if (!gInstVbo) glGenBuffers(1, &gInstVbo);

    const float limitCap = gSettings.render.drawDistance;       // 0 = unlimited
    const float minAng   = gSettings.render.cullMinAngle;
    const float fullD    = cfg.fullDistance;
    const float lodD     = cfg.lodDistance;
    const float minDen   = cfg.minDensity < 0.f ? 0.f : (cfg.minDensity > 1.f ? 1.f : cfg.minDensity);
    static std::vector<float> sNear, sFar;                       // 6 floats per instance, reused every frame

    glEnableVertexAttribArray(sv.locInstPos);
    glEnableVertexAttribArray(sv.locInstRot);
    fnDivisor(sv.locInstPos, 1);
    fnDivisor(sv.locInstRot, 1);

    int drawn = 0, culled = 0;
    for (Type& t : gTypes) {
        if (t.inst.empty()) continue;
        Mesh* m = &gMeshes[t.mesh];
        if (!m->vbo) continue;
        sNear.clear(); sFar.clear();
        for (const Inst& in : t.inst) {
            const float dx = in.bx - camX, dy = in.by - camY, dz = in.bz - camZ;
            const float d2 = dx * dx + dy * dy + dz * dz;           // squared distances: no sqrt per instance per frame
            float limit = in.br < 1.2f ? cfg.smallDistance : (in.br < 3.f ? cfg.midDistance : cfg.treeDistance);
            if (limitCap > 0.f && limit > limitCap) limit = limitCap;
            { const float lim = limit + in.br; if (d2 > lim * lim) { culled++; continue; } }
            if (minAng > 0.f && in.br * in.br < minAng * minAng * d2) { culled++; continue; }
            if (d2 > fullD * fullD) {
                const float span2 = limit > fullD ? limit * limit - fullD * fullD : 1.f;
                float f = (d2 - fullD * fullD) / span2; if (f > 1.f) f = 1.f;      // density ramp over squared distance
                if (in.rank >= 1.f - (1.f - minDen) * f) { culled++; continue; }       // keep while rank < density
            }
            if (frustum && !API_sphereInFrustum(frustum, in.bx, in.by, in.bz, in.br)) { culled++; continue; }
            std::vector<float>& dst = (d2 > lodD * lodD && t.lodVbo) ? sFar : sNear;
            dst.push_back(in.x); dst.push_back(in.y); dst.push_back(in.z); dst.push_back(in.s); dst.push_back(in.sn); dst.push_back(in.cs);
        }
        for (int pass = 0; pass < 2; pass++) {
            std::vector<float>& list = pass == 0 ? sNear : sFar;
            const int n = (int)(list.size() / 6);
            if (!n) continue;
            // the instance buffer: (x y z scale) + (sin cos) = 24 bytes per instance, re-specified every draw (orphaned: no stall on the previous one)
            glBindBuffer(GL_ARRAY_BUFFER, gInstVbo);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(list.size() * sizeof(float)), list.data(), GL_STREAM_DRAW);
            glVertexAttribPointer(sv.locInstPos, 4, GL_FLOAT, GL_FALSE, 6 * (int)sizeof(float), (void*)0);
            glVertexAttribPointer(sv.locInstRot, 2, GL_FLOAT, GL_FALSE, 6 * (int)sizeof(float), (void*)(4 * sizeof(float)));
            bindVBOAttribs(pass == 0 ? m->vbo : t.lodVbo);          // (binds GL_ARRAY_BUFFER for the model's own attributes)
            bool curDouble = false; float curCut = 0.01f;
            for (int pi = 0; pi < m->partCount && pi < MAX_MESH_PARTS; pi++) {
                const MeshPart& mp = m->parts[pi];
                const int first = pass == 0 ? mp.start : t.lodParts[pi].start;
                const int count = pass == 0 ? mp.count : t.lodParts[pi].count;
                if (count < 3) continue;
                const bool hasMat = mp.mat >= 0 && mp.mat < m->matCount;
                const GLuint tex = (hasMat && m->mats[mp.mat].tex) ? m->mats[mp.mat].tex : API_gWhiteTex;
                const float cut = (hasMat && m->mats[mp.mat].alphaCut > 0.f) ? m->mats[mp.mat].alphaCut : 0.01f;
                const bool dbl = hasMat && m->mats[mp.mat].doubleSided;
                if (cut != curCut && sv.locAlphaCut >= 0) { glUniform1f(sv.locAlphaCut, cut); curCut = cut; }
                if (dbl != curDouble) { if (dbl) glDisable(GL_CULL_FACE); else glEnable(GL_CULL_FACE); curDouble = dbl; }
                GL_BindTexture(GL_TEXTURE_2D, tex);
                Prof::countDraw(GL_TRIANGLES, count * n);
                fnDrawInst(GL_TRIANGLES, first, count, n);
            }
            if (curDouble) glEnable(GL_CULL_FACE);
            if (curCut != 0.01f && sv.locAlphaCut >= 0) glUniform1f(sv.locAlphaCut, 0.01f);
            drawn += n;
        }
    }

    // restore: plain attributes, no divisor, the normal (non-instanced) path
    fnDivisor(sv.locInstPos, 0);
    fnDivisor(sv.locInstRot, 0);
    glDisableVertexAttribArray(sv.locInstPos);
    glDisableVertexAttribArray(sv.locInstRot);
    glUniform1f(sv.locInstanced, 0.f);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    SceneVariants_use(SV_FULL);                                   // back to the full program for everything that follows
    Prof::countCull(Prof::CullChunks, drawn + culled);
    Prof::countCull(Prof::CullDistance, culled);
}
