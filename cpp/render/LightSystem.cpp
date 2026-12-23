// =============================================================================
// engine/LightSystem.cpp
// =============================================================================
#include "render/LightSystem.h"
#include "foundation/EngineSettings.h"
#include "foundation/MemoryManager.h"
#include "io/FileSystem.h"
#include <GLES2/gl2.h>
#include "render/UniformMirror.h"   // the lighting uniforms are recorded for the scene shader variants (SceneVariants.cpp)
#include <android/asset_manager.h>
#include <android/log.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

#define LGT_TAG "LightSys"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, LGT_TAG, __VA_ARGS__)

LightData gLightData;

// ── Uniform location cache ─────────────────────────────────────────────────────
// Populated on first LightSystem_apply() call after a new GL program is bound.
// If the program changes (context loss) caller must call LightSystem_reset().
static GLuint sCachedProg  = 0;
static GLint  sLocSunDir   = -1, sLocSunColor   = -1;
static GLint  sLocAmbient  = -1;
static GLint  sLocExposure = -1, sLocGamma      = -1;
static GLint  sLocSunL     = -1, sLocInvGamma   = -1;   // unit sun direction and 1/gamma: derived on the CPU once, not per pixel
static GLint  sLocFogColor = -1, sLocFogDensity = -1;
static GLint  sLocPt0Pos=-1, sLocPt0Color=-1, sLocPt0Int=-1, sLocPt0Rad=-1;
static GLint  sLocPt1Pos=-1, sLocPt1Color=-1, sLocPt1Int=-1, sLocPt1Rad=-1;
// Realism uniforms (scene.frag) — see EngineSettings.h "graphics". -1 = shader lacks it.
static struct {
    GLint texLod=-1;
    GLint hemi=-1, groundTint=-1, wrap=-1, specPow=-1, specStr=-1, fresnel=-1, pbr=-1;
    GLint sat=-1, contrast=-1, grade=-1, fogHeight=-1, fogScatter=-1;
    GLint gDetail=-1, gScale=-1, dither=-1;
} sFx;

// ── Tiny JSON helpers — no heap allocation, no dependencies ───────────────────
// Supports:  "key": value   where value is a number, string, or [r,g,b] array.

static const char* skipWS(const char* p) {
    while (*p && (*p==' '||*p=='\t'||*p=='\r'||*p=='\n'||*p==',')) p++;
    return p;
}

// Find "key" in the JSON text, return pointer just past the ':' or nullptr.
static const char* findKey(const char* json, const char* key) {
    const char* p = json;
    int klen = (int)strlen(key);
    while (*p) {
        // Find opening quote
        while (*p && *p != '"') p++;
        if (!*p) break;
        p++; // skip '"'
        if (strncmp(p, key, klen)==0 && p[klen]=='"') {
            p += klen + 1; // skip key + closing quote
            p = skipWS(p);
            if (*p == ':') { p++; return skipWS(p); }
        } else {
            while (*p && *p != '"') p++;  // skip to end of this key
            if (*p) p++;                  // skip closing quote
        }
    }
    return nullptr;
}

// Parse a float value at p. Returns p advanced past the number.
static const char* parseFloat(const char* p, float* out) {
    char buf[32]; int i=0;
    p = skipWS(p);
    while (*p && ((*p>='0'&&*p<='9')||*p=='.'||*p=='-'||*p=='e'||*p=='E'||*p=='+') && i<31)
        buf[i++] = *p++;
    buf[i] = 0;
    if (i) *out = (float)atof(buf);
    return p;
}

// Parse [r, g, b] array at p into out[3].
static void parseVec3(const char* p, float out[3]) {
    if (!p) return;
    p = skipWS(p);
    if (*p == '[') p++;
    for (int i=0; i<3; i++) {
        p = skipWS(p);
        p = parseFloat(p, &out[i]);
        p = skipWS(p); // skip ','
    }
}

// Parse a single float value after a key.
static float parseKeyFloat(const char* json, const char* key, float def) {
    const char* p = findKey(json, key);
    if (!p) return def;
    float v = def;
    parseFloat(p, &v);
    return v;
}

static void parseKeyVec3(const char* json, const char* key, float out[3]) {
    const char* p = findKey(json, key);
    if (p) parseVec3(p, out);
}

// Find the start of a JSON sub-object { } or sub-array [ ] for a key.
static const char* findObject(const char* json, const char* key) {
    const char* p = findKey(json, key);
    if (!p) return nullptr;
    p = skipWS(p);
    if (*p == '{' || *p == '[') return p;
    return nullptr;
}

// =============================================================================
// LightSystem_load — parse world.lgt JSON from APK
// =============================================================================
bool LightSystem_load(const char* lgtFile, AAssetManager* mgr) {
    if (!lgtFile || !lgtFile[0]) return false;

    AAsset* a = FileSystem::openAsset(lgtFile);
    if (!a) { LOGE("Cannot open '%s'", lgtFile); return false; }

    int sz = (int)AAsset_getLength(a);
    char* buf = (char*)MM_ALLOC(sz + 1);
    if (!buf) { AAsset_close(a); return false; }
    AAsset_read(a, buf, sz);
    buf[sz] = '\0';
    AAsset_close(a);

    LightData& L = gLightData;
    // Reset to defaults before parsing so missing keys use sane values
    L = LightData{};

    // ── ambient ──────────────────────────────────────────────────────────────
    const char* amb = findObject(buf, "ambient");
    if (amb) {
        float col[3] = {L.ambientColor[0], L.ambientColor[1], L.ambientColor[2]};
        parseKeyVec3(amb, "color", col);
        L.ambientColor[0]=col[0]; L.ambientColor[1]=col[1]; L.ambientColor[2]=col[2];
        L.ambientIntensity = parseKeyFloat(amb, "intensity", L.ambientIntensity);
    }

    // ── directional ───────────────────────────────────────────────────────────
    const char* dir = findObject(buf, "directional");
    if (dir) {
        float d[3]={L.dirDir[0],L.dirDir[1],L.dirDir[2]};
        float c[3]={L.dirColor[0],L.dirColor[1],L.dirColor[2]};
        parseKeyVec3(dir, "direction", d);
        parseKeyVec3(dir, "color", c);
        for(int i=0;i<3;i++){L.dirDir[i]=d[i]; L.dirColor[i]=c[i];}
        L.dirIntensity = parseKeyFloat(dir, "intensity", L.dirIntensity);
    }

    // ── point lights ──────────────────────────────────────────────────────────
    // Expected keys: "point0", "point1"
    const char* ptKeys[2] = {"point0", "point1"};
    for (int pi=0; pi<2; pi++) {
        const char* pt = findObject(buf, ptKeys[pi]);
        if (!pt) continue;
        float pos[3]={0,0,0}, col[3]={1,1,1};
        parseKeyVec3(pt, "position", pos);
        parseKeyVec3(pt, "color",    col);
        for(int i=0;i<3;i++){L.pt[pi].pos[i]=pos[i]; L.pt[pi].color[i]=col[i];}
        L.pt[pi].intensity = parseKeyFloat(pt, "intensity", 0.f);
        L.pt[pi].radius    = parseKeyFloat(pt, "radius",   10.f);
    }

    // ── hdr ───────────────────────────────────────────────────────────────────
    const char* hdr = findObject(buf, "hdr");
    if (hdr) {
        L.exposure = parseKeyFloat(hdr, "exposure", L.exposure);
        L.gamma    = parseKeyFloat(hdr, "gamma",    L.gamma);
    }

    // ── fog ───────────────────────────────────────────────────────────────────
    const char* fog = findObject(buf, "fog");
    if (fog) {
        float fc[3]={L.fogColor[0],L.fogColor[1],L.fogColor[2]};
        parseKeyVec3(fog, "color", fc);
        for(int i=0;i<3;i++) L.fogColor[i]=fc[i];
        L.fogDensity = parseKeyFloat(fog, "density", L.fogDensity);
    }

    L.loaded = true;
    MM_FREE(buf);

    LOGI("Loaded '%s': sun=(%.2f,%.2f,%.2f) exp=%.2f fog=%.4f pt0_int=%.2f pt1_int=%.2f",
         lgtFile,
         L.dirDir[0], L.dirDir[1], L.dirDir[2],
         L.exposure, L.fogDensity,
         L.pt[0].intensity, L.pt[1].intensity);
    return true;
}

// =============================================================================
// LightSystem_apply — upload uniforms to currently bound program
// =============================================================================
void LightSystem_apply() {
    GLint prog = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
    if (!prog) return;

    // Re-cache uniform locations if program changed
    if ((GLuint)prog != sCachedProg) {
        sCachedProg   = (GLuint)prog;
        sLocSunDir    = glGetUniformLocation(prog, "uSunDir");
        sLocSunColor  = glGetUniformLocation(prog, "uSunColor");
        sLocAmbient   = glGetUniformLocation(prog, "uAmbient");
        sLocExposure  = glGetUniformLocation(prog, "uExposure");
        sLocGamma     = glGetUniformLocation(prog, "uGamma");
        sLocSunL      = glGetUniformLocation(prog, "uSunL");
        sLocInvGamma  = glGetUniformLocation(prog, "uInvGamma");
        sLocFogColor  = glGetUniformLocation(prog, "uFogColor");
        sLocFogDensity= glGetUniformLocation(prog, "uFogDensity");
        sLocPt0Pos    = glGetUniformLocation(prog, "uPt0Pos");
        sLocPt0Color  = glGetUniformLocation(prog, "uPt0Color");
        sLocPt0Int    = glGetUniformLocation(prog, "uPt0Intensity");
        sLocPt0Rad    = glGetUniformLocation(prog, "uPt0Radius");
        sLocPt1Pos    = glGetUniformLocation(prog, "uPt1Pos");
        sLocPt1Color  = glGetUniformLocation(prog, "uPt1Color");
        sLocPt1Int    = glGetUniformLocation(prog, "uPt1Intensity");
        sLocPt1Rad    = glGetUniformLocation(prog, "uPt1Radius");
        sFx.hemi       = glGetUniformLocation(prog, "uHemiStrength");
        sFx.groundTint = glGetUniformLocation(prog, "uGroundTint");
        sFx.wrap       = glGetUniformLocation(prog, "uWrap");
        sFx.texLod     = glGetUniformLocation(prog, "uTexLod");
        sFx.specPow    = glGetUniformLocation(prog, "uSpecPower");
        sFx.specStr    = glGetUniformLocation(prog, "uSpecStrength");
        sFx.fresnel    = glGetUniformLocation(prog, "uFresnel");
        sFx.pbr        = glGetUniformLocation(prog, "uPBR");
        sFx.sat        = glGetUniformLocation(prog, "uSaturation");
        sFx.contrast   = glGetUniformLocation(prog, "uContrast");
        sFx.grade      = glGetUniformLocation(prog, "uColorGrade");
        sFx.fogHeight  = glGetUniformLocation(prog, "uFogHeightFalloff");
        sFx.fogScatter = glGetUniformLocation(prog, "uFogSunScatter");
        sFx.gDetail    = glGetUniformLocation(prog, "uGroundDetail");
        sFx.gScale     = glGetUniformLocation(prog, "uGroundDetailScale");
        sFx.dither     = glGetUniformLocation(prog, "uDither");
    }

    const LightData& L = gLightData;

    // Sun direction
    float sd[3] = { L.dirDir[0]*L.dirIntensity,
                    L.dirDir[1]*L.dirIntensity,
                    L.dirDir[2]*L.dirIntensity };
    if (sLocSunDir   >=0) glUniform3f(sLocSunDir,   sd[0], sd[1], sd[2]);
    // Unit direction toward the sun for the scene shaders. Recomputed only when the light direction changes (a sqrt and a divide, once,
    // instead of a normalize() in every fragment).
    if (sLocSunL >= 0) {
        static float sLastDir[3] = { 0.f, 0.f, 0.f }, sUnit[3] = { 0.f, 1.f, 0.f };
        if (L.dirDir[0] != sLastDir[0] || L.dirDir[1] != sLastDir[1] || L.dirDir[2] != sLastDir[2]) {
            sLastDir[0] = L.dirDir[0]; sLastDir[1] = L.dirDir[1]; sLastDir[2] = L.dirDir[2];
            const float len2 = sLastDir[0]*sLastDir[0] + sLastDir[1]*sLastDir[1] + sLastDir[2]*sLastDir[2];
            const float inv  = len2 > 1e-12f ? 1.f / sqrtf(len2) : 0.f;
            sUnit[0] = sLastDir[0]*inv; sUnit[1] = len2 > 1e-12f ? sLastDir[1]*inv : 1.f; sUnit[2] = sLastDir[2]*inv;
        }
        glUniform3f(sLocSunL, sUnit[0], sUnit[1], sUnit[2]);
    }
    // Sun colour x intensity. (uSunDir is normalised in the vertex shader, so
    // the intensity multiplied into `sd` above never reached the lighting —
    // world.lgt's "directional.intensity" had no effect until it was folded in here.)
    float sc[3] = { L.dirColor[0]*L.dirIntensity,
                    L.dirColor[1]*L.dirIntensity,
                    L.dirColor[2]*L.dirIntensity };
    if (sLocSunColor >=0) glUniform3fv(sLocSunColor, 1, sc);

    // Ambient (pre-multiplied by intensity)
    float amb[3] = { L.ambientColor[0]*L.ambientIntensity,
                     L.ambientColor[1]*L.ambientIntensity,
                     L.ambientColor[2]*L.ambientIntensity };
    if (sLocAmbient  >=0) glUniform3f(sLocAmbient, amb[0], amb[1], amb[2]);

    // HDR
    if (sLocExposure >=0) glUniform1f(sLocExposure, L.exposure);
    if (sLocGamma    >=0) glUniform1f(sLocGamma,    L.gamma);
    if (sLocInvGamma >=0) glUniform1f(sLocInvGamma, 1.f / (L.gamma > 0.1f ? L.gamma : 0.1f));

    // Fog
    if (sLocFogColor  >=0) glUniform3fv(sLocFogColor,  1, L.fogColor);
    if (sLocFogDensity>=0) glUniform1f(sLocFogDensity,  L.fogDensity);

    // Point lights
    if (sLocPt0Pos>=0) glUniform3fv(sLocPt0Pos,   1, L.pt[0].pos);
    if (sLocPt0Color>=0)glUniform3fv(sLocPt0Color, 1, L.pt[0].color);
    if (sLocPt0Int>=0) glUniform1f(sLocPt0Int,       L.pt[0].intensity);
    if (sLocPt0Rad>=0) glUniform1f(sLocPt0Rad,       L.pt[0].radius);

    if (sLocPt1Pos>=0) glUniform3fv(sLocPt1Pos,   1, L.pt[1].pos);
    if (sLocPt1Color>=0)glUniform3fv(sLocPt1Color, 1, L.pt[1].color);
    if (sLocPt1Int>=0) glUniform1f(sLocPt1Int,       L.pt[1].intensity);
    if (sLocPt1Rad>=0) glUniform1f(sLocPt1Rad,       L.pt[1].radius);

    // Realism controls from engine_config.toml "graphics" (cheap: 14 uniform writes)
    {
        const auto& G = gSettings.graphics;
        if (sFx.hemi      >=0) glUniform1f(sFx.hemi,      G.hemiStrength);
        if (sFx.groundTint>=0) glUniform3fv(sFx.groundTint,1,G.groundTint);
        if (sFx.wrap      >=0) glUniform1f(sFx.wrap,      G.wrap);
        if (sFx.texLod    >=0) glUniform3f(sFx.texLod, G.texLodStart, 1.f / (G.texLodRange > 0.01f ? G.texLodRange : 0.01f), G.texLod ? G.texLodBias : 0.f);
        if (sFx.specPow   >=0) glUniform1f(sFx.specPow,   G.specPower);
        if (sFx.specStr   >=0) glUniform1f(sFx.specStr,   G.specStrength);
        if (sFx.fresnel   >=0) glUniform1f(sFx.fresnel,   G.fresnel);
        if (sFx.pbr       >=0) glUniform3f(sFx.pbr, G.pbrRoughness, G.pbrMetallic, G.pbrSpecular);
        // grading is uploaded as a delta from neutral (see scene.frag)
        if (sFx.sat       >=0) glUniform1f(sFx.sat,       G.saturation - 1.f);
        if (sFx.contrast  >=0) glUniform1f(sFx.contrast,  G.contrast - 1.f);
        if (sFx.grade     >=0) glUniform3f(sFx.grade, G.colorGrade[0]-1.f, G.colorGrade[1]-1.f, G.colorGrade[2]-1.f);
        if (sFx.fogHeight >=0) glUniform1f(sFx.fogHeight, G.fogHeightFalloff);
        if (sFx.fogScatter>=0) glUniform1f(sFx.fogScatter,G.fogSunScatter);
        if (sFx.gDetail   >=0) glUniform1f(sFx.gDetail,   G.groundDetail);
        if (sFx.gScale    >=0) glUniform1f(sFx.gScale,    G.groundDetailScale);
        if (sFx.dither    >=0) glUniform1f(sFx.dither,    G.dither);
    }

    // Shadow strength + bias from engine_config.toml (uploaded every frame)
    static GLint sLocShadowStr = -1;
    static GLint sLocShadowBias = -1;
    if ((GLuint)prog != sCachedProg) {
        sLocShadowStr  = glGetUniformLocation(prog, "uShadowStrength");
        sLocShadowBias = glGetUniformLocation(prog, "uShadowBias");
    }
    float shadowStr  = gSettings.loaded ? gSettings.shadow.strength : 0.88f;
    float shadowBias = gSettings.loaded ? gSettings.shadow.bias     : 0.003f;

    // DYNAMIC-PER-DEVICE FIX:
    // engine_config.toml's bias (0.003 default) was hand-tuned on a 24-bit depth
    // framebuffer (confirmed: Poco C71 / Mali-G57 GL_Dump.log reports
    // "Depth bits: 24"). The Galaxy Tab / Adreno 504 GL_Dump.log confirms
    // its default framebuffer is only "Depth bits: 16" — a real, measured
    // difference between the two logs, not an assumption. A depth buffer
    // with 8 fewer bits has far coarser z-resolution, so a bias tuned for
    // 24-bit precision is proportionally too small on this device and can
    // under-correct shadow-map depth comparisons. We query the ACTUAL
    // framebuffer depth precision on the device the app is running on
    // (once, cached) and scale the bias accordingly instead of trusting a
    // single hardcoded constant for every GPU.
    static float sBiasScale = 0.0f;
    if (sBiasScale == 0.0f) {
        GLint depthBits = 24; // safe fallback if query fails
        glGetIntegerv(GL_DEPTH_BITS, &depthBits);
        if (depthBits <= 0) depthBits = 24;
        // Scale relative to the 24-bit baseline engine_config.toml was tuned on.
        sBiasScale = 24.0f / (float)depthBits;
        LOGI("Shadow bias auto-scale: depthBits=%d scale=%.3f", depthBits, sBiasScale);
    }
    shadowBias *= sBiasScale;

    if (sLocShadowStr  >= 0) glUniform1f(sLocShadowStr,  shadowStr);
    if (sLocShadowBias >= 0) glUniform1f(sLocShadowBias, shadowBias);
}

void LightSystem_reset() {
    sCachedProg = 0;
    sLocSunDir = sLocSunColor = sLocAmbient = -1;
    sLocExposure = sLocGamma = -1;
    sLocSunL = sLocInvGamma = -1;
    sLocFogColor = sLocFogDensity = -1;
    sLocPt0Pos=sLocPt0Color=sLocPt0Int=sLocPt0Rad=-1;
    sLocPt1Pos=sLocPt1Color=sLocPt1Int=sLocPt1Rad=-1;
    sFx = {};  sFx.texLod=sFx.hemi=sFx.groundTint=sFx.wrap=sFx.specPow=sFx.specStr=sFx.fresnel=-1;
    sFx.sat=sFx.contrast=sFx.grade=sFx.fogHeight=sFx.fogScatter=sFx.gDetail=sFx.gScale=sFx.dither=-1;
    gLightData = LightData{};
}
