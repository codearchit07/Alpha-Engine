// =============================================================================
// render/ShadowPass.cpp  -  Cascaded shadow maps (near + far), the shadow pass and the shadow uniforms
// (split out of the old render/*.cpp; shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
#include "render/RenderInternal.h"
#include <EGL/egl.h>


// =============================================================================
// Shadow pass — depth-only render from sun, PCF lookup in scene shader
// =============================================================================

// Shadow centre is set by world/*.cpp before calling API_buildLightVP
void API_setShadowCentre(float x, float y, float z) {
    gShadowCentreX = x; gShadowCentreY = y; gShadowCentreZ = z;
}

// Builds an ortho light VP centred on (cx,cy,cz). The centre is snapped to the
// shadow map's texel grid in light space, so as the player moves the map
// slides in whole-texel steps and shadow edges stop shimmering/crawling.
static void buildCascadeVP(float* outVP, const float* sunDir, float R, int res,
                           float cx, float cy, float cz)
{
    float lx=sunDir[0], ly=sunDir[1], lz=sunDir[2];
    float ll = sqrtf(lx*lx+ly*ly+lz*lz);
    if (ll<1e-4f) { lx=0.6f; ly=1.f; lz=0.5f; ll=sqrtf(lx*lx+ly*ly+lz*lz); }
    lx/=ll; ly/=ll; lz/=ll;
    if (R <= 0.f) R = 18.f;

    // Light-space basis — identical to matLookAt(eye = c + L*d, target = c):
    // forward f = -L, right r = f x worldUp, up u = r x f.
    {
        const float T  = (2.f*R) / (float)res;              // world size of one texel
        float fx=-lx, fy=-ly, fz=-lz;
        float rx=-fz, rz=fx;
        float rl=sqrtf(rx*rx+rz*rz);
        if (rl > 1e-5f) {
            rx/=rl; rz/=rl;
            float ux = -rz*fy, uy = rz*fx - rx*fz, uz = rx*fy;
            float dr = rx*cx + rz*cz;
            float du = ux*cx + uy*cy + uz*cz;
            float sr = floorf(dr/T + 0.5f)*T - dr;
            float su = floorf(du/T + 0.5f)*T - du;
            cx += rx*sr + ux*su;
            cy +=         uy*su;
            cz += rz*sr + uz*su;
        }
    }

    float ex = cx + lx*R*2.f;
    float ey = cy + ly*R*2.f;
    float ez = cz + lz*R*2.f;
    float V[16]; matLookAt(V, ex, ey, ez, cx, cy, cz);
    float P[16]; matOrtho(P, -R, R, -R, R, 0.1f, R*5.f);
    matMul(outVP, P, V);
}

void API_buildLightVP(const float* sunDir, float sceneRadius) {
    gShadowRangeR = sceneRadius;
    buildCascadeVP(gLightVP, sunDir, sceneRadius, SHADOW_RES,
                   gShadowCentreX, gShadowCentreY, gShadowCentreZ);
}

// Far cascade — same centre (the player), radius from engine_config.toml shadow.farRadius.
void API_buildLightVPFar(const float* sunDir) {
    if (!gShadowFarReady) return;
    buildCascadeVP(gLightVP2, sunDir, gFarRadiusUsed, gShadowRes2,
                   gShadowCentreX, gShadowCentreY, gShadowCentreZ);
}
bool  API_hasFarShadow()    { return gShadowFarReady && gShadowFBO2 && gShadowProg; }

// Mid cascade — between the near and far maps, same centre (the player), radius from engine_config.toml shadow.midRadius.
void API_buildLightVPMid(const float* sunDir) {
    if (!gShadowMidReady) return;
    buildCascadeVP(gLightVP3, sunDir, gMidRadiusUsed, gShadowRes3,
                   gShadowCentreX, gShadowCentreY, gShadowCentreZ);
}
bool  API_hasMidShadow()       { return gShadowMidReady && gShadowFBO3 && gShadowProg; }
float API_getMidShadowRadius() { return gMidRadiusUsed; }

// Same state setup as the far pass, different FBO / matrix. Returns false (and does nothing) without a mid map.
// End of a shadow pass (the shadow FBO is still bound): colour writes back on, and the colour attachment - which exists only because some
// drivers insist on one - is discarded so a tiled GPU does not store a 4096-wide RGBA buffer nobody reads. ES3 only, and the entry point
// comes from eglGetProcAddress (the build links libGLESv2 alone, so a direct call would be an unresolved symbol).
static void shadowPassFinished() {
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    typedef void (*PfnInvalidate)(GLenum, GLsizei, const GLenum*);
    static int            sTried = 0;
    static PfnInvalidate  sInvalidate = nullptr;
    if (!sTried) {
        sTried = 1;
        const char* v = (const char*)glGetString(GL_VERSION);
        if (v && strstr(v, "OpenGL ES 3")) sInvalidate = (PfnInvalidate)eglGetProcAddress("glInvalidateFramebuffer");
    }
    if (sInvalidate) { const GLenum att[1] = {GL_COLOR_ATTACHMENT0}; sInvalidate(GL_FRAMEBUFFER, 1, att); }
}

bool API_beginShadowPassMid() {
    if (!API_hasMidShadow()) return false;
    gCurShadowVP = gLightVP3;
    glBindFramebuffer(GL_FRAMEBUFFER, gShadowFBO3);
    glViewport(0, 0, gShadowRes3, gShadowRes3);
    Prof::addFillPixels(Prof::Pass::Shadow, (long long)gShadowRes3 * gShadowRes3);
    glDepthMask(GL_TRUE);                       // must precede glClear (see near pass)
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);   // depth-only pass: only the depth map is ever read, so no colour is written or cleared
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);  glCullFace(GL_FRONT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.0f, 1.0f);
    glUseProgram(gShadowProg);
    if (gShLocSkinned >= 0) glUniform1f(gShLocSkinned, 0.f);
    return true;
}

void API_endShadowPassMid(int screenW, int screenH) {
    if (!API_hasMidShadow()) return;
    glDisable(GL_POLYGON_OFFSET_FILL);
    shadowPassFinished();
    glBindFramebuffer(GL_FRAMEBUFFER, PostFX::MainFB());
    glViewport(0, 0, screenW, screenH);
    glCullFace(GL_BACK);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, gShadowTex3);
    glActiveTexture(GL_TEXTURE0);
    gCurShadowVP = gLightVP;
}
float API_getFarShadowRadius() { return gFarRadiusUsed; }

void API_beginShadowPass() {
    if (!gShadowSupported || !gShadowFBO) return;
    gCurShadowVP = gLightVP;
    glBindFramebuffer(GL_FRAMEBUFFER, gShadowFBO);
    glViewport(0, 0, SHADOW_RES, SHADOW_RES);
    Prof::addFillPixels(Prof::Pass::Shadow, (long long)SHADOW_RES * SHADOW_RES);
    // FIX: glDepthMask and glColorMask MUST be set BEFORE glClear.
    // If the previous scene draw left depth-write disabled (e.g. sky/transparent
    // pass), glClear(GL_DEPTH_BUFFER_BIT) silently does nothing — the old depth
    // data from the previous frame persists, producing ghost shadows that trail
    // behind the player as the frustum moves.
    glDepthMask(GL_TRUE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);   // depth-only pass: only the depth map is ever read, so no colour is written or cleared
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);  glCullFace(GL_FRONT);   // front-face cull reduces peter-panning
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.0f, 1.0f);
    glUseProgram(gShadowProg);
    if (gShLocSkinned >= 0) glUniform1f(gShLocSkinned, 0.f);
}

// Far cascade pass. Same state setup as the near pass, different FBO / matrix.
// Returns false (and does nothing) when the far cascade isn't available.
bool API_beginShadowPassFar() {
    if (!API_hasFarShadow()) return false;
    gCurShadowVP = gLightVP2;
    glBindFramebuffer(GL_FRAMEBUFFER, gShadowFBO2);
    glViewport(0, 0, gShadowRes2, gShadowRes2);
    Prof::addFillPixels(Prof::Pass::Shadow, (long long)gShadowRes2 * gShadowRes2);
    glDepthMask(GL_TRUE);                       // must precede glClear (see near pass)
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);   // depth-only pass: only the depth map is ever read, so no colour is written or cleared
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);  glCullFace(GL_FRONT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.0f, 1.0f);
    glUseProgram(gShadowProg);
    if (gShLocSkinned >= 0) glUniform1f(gShLocSkinned, 0.f);
    return true;
}

void API_endShadowPassFar(int screenW, int screenH) {
    if (!API_hasFarShadow()) return;
    glDisable(GL_POLYGON_OFFSET_FILL);
    shadowPassFinished();
    glBindFramebuffer(GL_FRAMEBUFFER, PostFX::MainFB());   // the scene target when PostFX is active, else the screen
    glViewport(0, 0, screenW, screenH);
    glCullFace(GL_BACK);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, gShadowTex2);
    glActiveTexture(GL_TEXTURE0);
    gCurShadowVP = gLightVP;
}

void API_drawNodeShadow(int meshIdx, float x, float y, float z, float ry,
                        float sx, float sy, float sz, GLuint overrideVBO,
                        const float* gpuBones, int gpuBoneVecs) {
    if (!gShadowProg || meshIdx<0 || meshIdx>=gMeshCount) return;
    Mesh* m = &gMeshes[meshIdx];
    if (!m->vbo) return;
    // GPU-skinned character: needs the shadow program's skinning inputs. If it
    // doesn't have them, skip (the CPU buffer isn't being updated in this mode).
    const bool wantGpu = gpuBones && gpuBoneVecs > 0 && gGpuSkinAvail && gGpuSkinEnabled;
    if (wantGpu && !gGpuSkinShadowOk) return;
    const bool gpu = wantGpu && ensureSkinVBO(*m);
    // FIX: Build full TRS matrix so scaled objects (e.g. player at scale 0.01)
    // cast correctly-sized shadows.  The old matModel() only encoded T+Ry, so
    // the player's depth footprint in the shadow map was 100× too large, making
    // every shadow lookup fail the depth test.
    float T_[16], Ry_[16], S_[16], TRy_[16], M[16], MVP[16];
    matTranslate(T_, x, y, z);
    matRotateY(Ry_, ry * (3.14159265f / 180.f));
    matScale3(S_, sx, sy, sz);
    matMul(TRy_, T_, Ry_);
    matMul(M, TRy_, S_);
    matMul(MVP, gCurShadowVP, M);
    glUniformMatrix4fv(gShadowLocMVP, 1, GL_FALSE, MVP);
    if (gpu) {
        glBindBuffer(GL_ARRAY_BUFFER, m->skinVBO);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, SKIN_STRIDE_BYTES, (void*)0);
        glEnableVertexAttribArray(gShLocJoints);
        glVertexAttribPointer(gShLocJoints,  4, GL_FLOAT, GL_FALSE, SKIN_STRIDE_BYTES, (void*)(8*sizeof(float)));
        glEnableVertexAttribArray(gShLocWeights);
        glVertexAttribPointer(gShLocWeights, 4, GL_FLOAT, GL_FALSE, SKIN_STRIDE_BYTES, (void*)(12*sizeof(float)));
        glUniform1f(gShLocSkinned, 1.f);
        glUniform4fv(gShLocBones, gpuBoneVecs, gpuBones);
        if (m->skinIBO) {
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m->skinIBO);
            (Prof::countDraw(GL_TRIANGLES, m->vertCount), glDrawElements(GL_TRIANGLES, m->vertCount, GL_UNSIGNED_SHORT, (const void*)0));
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        } else {
            (Prof::countDraw(GL_TRIANGLES, m->vertCount), glDrawArrays(GL_TRIANGLES, 0, m->vertCount));
        }
        glUniform1f(gShLocSkinned, 0.f);
        glDisableVertexAttribArray(gShLocJoints);
        glDisableVertexAttribArray(gShLocWeights);
        glDisableVertexAttribArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        return;
    }
    GLuint vbo = overrideVBO ? overrideVBO : (m->dynVBO ? m->dynVBO : m->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GPUVert), (void*)0);
    (Prof::countDraw(GL_TRIANGLES, m->vertCount), glDrawArrays(GL_TRIANGLES, 0, m->vertCount));
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void API_drawNodeShadowMat(int meshIdx, const float* M) {
    if (!gShadowProg || meshIdx<0 || meshIdx>=gMeshCount) return;
    Mesh* m = &gMeshes[meshIdx];
    if (!m->vbo) return;
    float MVP[16]; matMul(MVP, gCurShadowVP, M);
    glUniformMatrix4fv(gShadowLocMVP, 1, GL_FALSE, MVP);
    glBindBuffer(GL_ARRAY_BUFFER, m->vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(GPUVert), (void*)0);
    (Prof::countDraw(GL_TRIANGLES, m->vertCount), glDrawArrays(GL_TRIANGLES, 0, m->vertCount));
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void API_endShadowPass(int screenW, int screenH) {
    // BUG FIX: this only checked gShadowSupported (extension present), not
    // gShadowFBO — but the compat layer can force gShadowFBO to 0 (shadows
    // disabled for this device/driver) while leaving gShadowSupported true.
    // In that state, gShadowTex is a valid, allocated depth texture that
    // was NEVER ACTUALLY RENDERED INTO (created with nullptr data, so its
    // contents are undefined/uninitialized GPU memory) — binding it here
    // for the main shader's uShadowMap sampler would feed genuinely
    // uninitialized memory into the per-pixel shadow comparison, producing
    // noisy, spatially-varying (not uniform) garbage that would look
    // exactly like unpredictable banding/blotching. The only current
    // caller (world/*.cpp) already gates on the same underlying flag this
    // relies on (CompatRenderer::isEnabled is a direct passthrough to
    // GPUCompat::isFeatureEnabled — verified, not assumed) so this
    // specific path isn't reachable today, but this function should be
    // safe on its own rather than depend on every future caller getting
    // the guard exactly right.
    if (!gShadowSupported || !gShadowFBO) return;
    glDisable(GL_POLYGON_OFFSET_FILL);
    shadowPassFinished();
    glBindFramebuffer(GL_FRAMEBUFFER, PostFX::MainFB());   // the scene target when PostFX is active, else the screen
    glViewport(0, 0, screenW, screenH);
    glCullFace(GL_BACK);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, gShadowTex);
    glActiveTexture(GL_TEXTURE0);
}

// On a frame where the shadow pass is skipped (shadow.updateEvery > 1) the maps are NOT re-rendered, but the scene shader
// must still find them: texture units 1 / 2 are rebound by other passes in between (the sky, the UI, texture uploads), and an
// unbound unit made every other frame sample the wrong texture (the dark -> light -> dark blinking).
void API_rebindShadowMaps() {
    if (gShadowSupported && gShadowFBO) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, gShadowTex);
    }
    if (API_hasFarShadow()) {
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, gShadowTex2);
    }
    if (API_hasMidShadow()) {
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, gShadowTex3);
    }
    glActiveTexture(GL_TEXTURE0);
}

GLuint API_getShadowMapTexture() {
    return (gShadowSupported && gShadowFBO) ? gShadowTex : 0;
}


void API_uploadLightVP() {
    // the scene shader samples every cascade map each frame: they count as touched textures (their size is the PCF read footprint)
    if (gShadowSupported && gShadowFBO) Prof::countTexBind(gShadowTex);
    if (API_hasFarShadow()) Prof::countTexBind(gShadowTex2);
    if (API_hasMidShadow()) Prof::countTexBind(gShadowTex3);
    if (gShadowSceneLoc_lightVP>=0)
        glUniformMatrix4fv(gShadowSceneLoc_lightVP, 1, GL_FALSE, gLightVP);
    // Far cascade: matrix + on/off flag (off when the far pass didn't run this
    // frame, e.g. shadows disabled, so the shader never samples a stale map).
    if (gShadowSceneLoc_lightVP2>=0)
        glUniformMatrix4fv(gShadowSceneLoc_lightVP2, 1, GL_FALSE, gLightVP2);
    if (gShadowSceneLoc_lightVP3>=0)
        glUniformMatrix4fv(gShadowSceneLoc_lightVP3, 1, GL_FALSE, gLightVP3);
    // Distance fade of the near shadow: full strength up to 75% of the range, none at the range
    if (gShadowSceneLoc_centre>=0) glUniform3f(gShadowSceneLoc_centre, gShadowCentreX, gShadowCentreY, gShadowCentreZ);
    if (gShadowSceneLoc_range>=0)  glUniform1f(gShadowSceneLoc_range, gShadowRangeR);
}
void API_setFarShadowActive(bool on) {
    glUseProgram(API_gProg);
    if (gShadowSceneLoc_farOn>=0) glUniform1f(gShadowSceneLoc_farOn, (on && API_hasFarShadow()) ? 1.f : 0.f);
    glUseProgram(0);
}

void API_setMidShadowActive(bool on) {
    glUseProgram(API_gProg);
    if (gShadowSceneLoc_midOn>=0) glUniform1f(gShadowSceneLoc_midOn, (on && API_hasMidShadow()) ? 1.f : 0.f);
    glUseProgram(0);
}

// ── Runtime shadow parameter control — call each frame before API_beginDraw ──
// strength  : 0=no shadow, 1=fully black shadow  (engine_config.toml shadow.strength)
// bias      : depth offset to fight shadow acne   (engine_config.toml shadow.bias)
// pcfRadius : kernel spread in texels             (engine_config.toml shadow.pcfRadius)
//             0.0 = sharpest (1-tap, no blur)
//             1.0 = soft 3×3 PCF (default)
//             2.0 = extra-soft (wide penumbra)
void API_setShadowParams(float strength, float bias, float pcfRadius, float ambientFill) {
    glUseProgram(API_gProg);
    if (gShadowSceneLoc_ambFill   >= 0) glUniform1f(gShadowSceneLoc_ambFill,   ambientFill);
    if (gShadowSceneLoc_strength  >= 0) glUniform1f(gShadowSceneLoc_strength,  strength);
    if (gShadowSceneLoc_bias      >= 0) glUniform1f(gShadowSceneLoc_bias,      bias);
    // render.shadowFilterTaps = 0: one bilinear tap everywhere (the shader's cheapest path: a radius of ~0), whatever shadow.pcfRadius says
    if (gShadowSceneLoc_pcfRadius >= 0) glUniform1f(gShadowSceneLoc_pcfRadius, gSettings.render.shadowFilterTaps > 0.5f ? pcfRadius : 0.f);
    glUseProgram(0);
}

