// =============================================================================
// render/RenderInit.cpp  -  API_init (shaders, ground, sky sphere), resize, destroy
// (split out of the old render/*.cpp; shared state: RenderInternal.h, public API: RenderAPI.h)
// =============================================================================
#include "render/RenderInternal.h"
#include "render/SceneVariants.h"
#include "render/ShaderSource.h"


// =============================================================================
// Init — shaders, ground, bullet mesh, trail VBO, skydome sphere
// =============================================================================
GLuint RenderInternal::compileShader(GLenum type, const char* src) {
    GLuint s=glCreateShader(type); glShaderSource(s,1,&src,nullptr); glCompileShader(s);
    GLint ok=0; glGetShaderiv(s,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[512];glGetShaderInfoLog(s,512,nullptr,log);LOGE("Shader:%s",log);}
    return s;
}

// One cascade's render target: a depth texture + a colour texture (some drivers need a colour attachment) on one FBO.
// Returns false (everything it made is deleted again) when the framebuffer is not complete.
static bool createCascadeTargets(int res, const char* name, GLuint& fbo, GLuint& depthTex, GLuint& colorTex) {
    glGenTextures(1, &depthTex);
    glBindTexture(GL_TEXTURE_2D, depthTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, res, res, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    Prof::registerTexture(depthTex, res, res, 4, false);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenTextures(1, &colorTex);
    glBindTexture(GL_TEXTURE_2D, colorTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, res, res, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    Prof::registerTexture(colorTex, res, res, 4, false);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);

    fbo = ::GLGuard::safeGenFBO(name);   // (GL_GUARD_FBO needs a string literal)
    bool ok = false;
    if (fbo) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTex, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0);
        const GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, PostFX::MainFB());
        ok = (st == GL_FRAMEBUFFER_COMPLETE);
        if (!ok) LOGE("%s shadow FBO incomplete 0x%X", name, st);
    } else {
        LOGE("%s shadow FBO creation failed", name);
    }
    if (!ok) {
        if (fbo)      { glDeleteFramebuffers(1, &fbo); fbo = 0; }
        if (depthTex) { glDeleteTextures(1, &depthTex); depthTex = 0; }
        if (colorTex) { glDeleteTextures(1, &colorTex); colorTex = 0; }
    }
    return ok;
}

void API_init(AAssetManager* mgr, int /*w*/, int /*h*/) {
    gAPIMgr = mgr;
    // Invalidate any cached shader binaries — the shader source has changed
    // (new uniforms: uShadowBias, uLightVP, uGamma, vWorldPos, etc.).
    // Without this, ProgramCache loads the old binary which has different
    // uniform locations → all lighting uniforms are -1 → black scene.
    ProgramCache_invalidateAll();
    memset(gMeshes,0,sizeof(gMeshes));
    memset(gBatches,0,sizeof(gBatches));
    memset(gNodeBatched,0,sizeof(gNodeBatched));

    // Staging buffers — allocated from gLoadArena (DynamicArena, demand-paged).
    // The arena grows as needed; no fixed cap. After loadScene() completes,
    // MemoryManager_endLoad() resets + decommits the arena — slabs are pooled
    // for reuse on the next load so no new OS alloc is needed.
    stgPos  = gLoadArena.allocArray<StgV3>(STAGE_VERTS);
    stgUV   = gLoadArena.allocArray<StgV2>(STAGE_VERTS);
    stgNorm = gLoadArena.allocArray<StgV3>(STAGE_VERTS);
    stgVert = gLoadArena.allocArray<GPUVert>(STAGE_FACES);

    // White 1×1 texture
    unsigned int wh=0xffffffff;
    glGenTextures(1,&API_gWhiteTex); glBindTexture(GL_TEXTURE_2D,API_gWhiteTex);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,&wh);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);

    // ── Main scene shader ──────────────────────────────────────────────────────
    // Lighting model: ambient + diffuse + specular (Blinn-Phong) + HDR exposure
    //   tone-map + exponential fog.  All parameters driven by world.lgt at runtime.
    // uTint.a >= 0: blend tint colour over texture.
    // uTint.a <  0: solid-colour mode (ground) — texture ignored.
    // ── Shaders: ACES tonemapping · PCF shadow · sRGB decode · point lights ────
    // uTint.a >= 0: tint blend over texture (normal meshes)
    // uTint.a <  0: solid-colour mode (ground) — no tonemapping, direct output
    std::string vsSrc = ShaderSource_load("res://shaders/scene.vert");
    std::string fsSrc = ShaderSource_load("res://shaders/scene.frag");
    if (vsSrc.empty() || fsSrc.empty()) LOGE("Failed to load res://shaders/scene.vert / scene.frag");
    {   // GPU skinning capability (see patchBoneVecs)
        GLint maxVU = 0; glGetIntegerv(GL_MAX_VERTEX_UNIFORM_VECTORS, &maxVU);
        gGpuSkinAvail = (maxVU >= 300);   // 216 bone vectors + the scene shader's own uniforms
        if (!gGpuSkinAvail) patchBoneVecs(&vsSrc[0]);
        LOGI("GPU skinning: MAX_VERTEX_UNIFORM_VECTORS=%d -> %s", (int)maxVU,
             gGpuSkinAvail ? "available" : "unavailable (CPU skinning)");
    }
    const char* vs = vsSrc.c_str();
    const char* fs = fsSrc.c_str();
    // Route through ProgramCache: compile once, load binary every launch after.
    // glBindAttribLocation must be set BEFORE link; ProgramCache handles this
    // by always compiling fresh on first call, saving the binary, then loading
    // the pre-linked binary on subsequent launches (attrib locations are baked in).
    API_gProg = ProgramCache_getProgram(vs, fs, "scene");
    if (!API_gProg) {
        // Fallback: compile directly if ProgramCache/OES unavailable
        GLuint sv=compileShader(GL_VERTEX_SHADER,vs);
        GLuint sf=compileShader(GL_FRAGMENT_SHADER,fs);
        API_gProg=glCreateProgram();
        glAttachShader(API_gProg,sv); glAttachShader(API_gProg,sf);
        glBindAttribLocation(API_gProg,0,"aPos");
        glBindAttribLocation(API_gProg,1,"aNorm");
        glBindAttribLocation(API_gProg,2,"aUV");
        glLinkProgram(API_gProg);
        glDeleteShader(sv); glDeleteShader(sf);
    }
    SceneVariants_build();            // the lean static-chunk / vegetation programs (own shader files); before the default uniforms below are written
    API_loc_aPos =glGetAttribLocation (API_gProg,"aPos");
    API_loc_aNorm=glGetAttribLocation (API_gProg,"aNorm");
    API_loc_aUV  =glGetAttribLocation (API_gProg,"aUV");
    API_loc_uMVP =glGetUniformLocation(API_gProg,"uMVP");
    API_loc_uModel=glGetUniformLocation(API_gProg,"uModel");
    API_loc_uTex =glGetUniformLocation(API_gProg,"uTex");
    API_loc_uTint=glGetUniformLocation(API_gProg,"uTint");
    // ── Lighting uniform locations ─────────────────────────────────────────────
    API_loc_uSunDir   =glGetUniformLocation(API_gProg,"uSunDir");
    API_loc_uSunColor =glGetUniformLocation(API_gProg,"uSunColor");
    API_loc_uAmbient  =glGetUniformLocation(API_gProg,"uAmbient");
    API_loc_uExposure =glGetUniformLocation(API_gProg,"uExposure");
    API_loc_uFogColor =glGetUniformLocation(API_gProg,"uFogColor");
    API_loc_uFogDensity=glGetUniformLocation(API_gProg,"uFogDensity");
    gLocCamPos        =glGetUniformLocation(API_gProg,"uCamPos");
    gLocAlphaCut      =glGetUniformLocation(API_gProg,"uAlphaCut");
    gLocJoints  = glGetAttribLocation (API_gProg,"aJoints");
    gLocWeights = glGetAttribLocation (API_gProg,"aWeights");
    gLocBones   = glGetUniformLocation(API_gProg,"uBones");
    gLocSkinned = glGetUniformLocation(API_gProg,"uSkinned");
    gLocOutline = glGetUniformLocation(API_gProg,"uOutline");
    gLocInstPos = glGetAttribLocation (API_gProg,"aInstPos");
    gLocInstRot = glGetAttribLocation (API_gProg,"aInstRot");
    gLocInstanced = glGetUniformLocation(API_gProg,"uInstanced");
    if (gLocJoints<0 || gLocWeights<0 || gLocBones<0 || gLocSkinned<0) {
        if (gGpuSkinAvail) LOGW("GPU skinning: scene program lacks skinning inputs (joints=%d weights=%d bones=%d skinned=%d) - CPU skinning",
                                (int)gLocJoints,(int)gLocWeights,(int)gLocBones,(int)gLocSkinned);
        gGpuSkinAvail = false;
    }
    gShadowSceneLoc_lightVP   =glGetUniformLocation(API_gProg,"uLightVP");
    gShadowSceneLoc_shadowMap =glGetUniformLocation(API_gProg,"uShadowMap");
    gShadowSceneLoc_strength  =glGetUniformLocation(API_gProg,"uShadowStrength");
    gShadowSceneLoc_bias      =glGetUniformLocation(API_gProg,"uShadowBias");
    gShadowSceneLoc_pcfRadius =glGetUniformLocation(API_gProg,"uShadowPCFRadius");
    gShadowSceneLoc_texel      =glGetUniformLocation(API_gProg,"uShadowTexel");
    gShadowSceneLoc_ambFill    =glGetUniformLocation(API_gProg,"uShadowAmbient");
    gShadowSceneLoc_lightVP2   =glGetUniformLocation(API_gProg,"uLightVP2");
    gShadowSceneLoc_shadowMap2 =glGetUniformLocation(API_gProg,"uShadowMap2");
    gShadowSceneLoc_farOn      =glGetUniformLocation(API_gProg,"uFarShadowOn");
    gShadowSceneLoc_centre     =glGetUniformLocation(API_gProg,"uShadowCentre");
    gShadowSceneLoc_range      =glGetUniformLocation(API_gProg,"uShadowRange");
    gShadowSceneLoc_farTexel   =glGetUniformLocation(API_gProg,"uFarTexel");
    gShadowSceneLoc_farBias    =glGetUniformLocation(API_gProg,"uFarBias");
    gShadowSceneLoc_lightVP3   =glGetUniformLocation(API_gProg,"uLightVP3");
    gShadowSceneLoc_shadowMap3 =glGetUniformLocation(API_gProg,"uShadowMap3");
    gShadowSceneLoc_midOn      =glGetUniformLocation(API_gProg,"uMidShadowOn");
    gShadowSceneLoc_midTexel   =glGetUniformLocation(API_gProg,"uMidTexel");
    gShadowSceneLoc_midBias    =glGetUniformLocation(API_gProg,"uMidBias");
    GLint locGamma      =glGetUniformLocation(API_gProg,"uGamma");
    glUseProgram(API_gProg);
    // ── Hardcoded lighting defaults — override by world.lgt at runtime ─────────
    // Bright defaults so scene is always visible even if world.lgt fails to load.
    if(API_loc_uSunDir   >=0) glUniform3f(API_loc_uSunDir,   0.6f, 0.55f, 0.3f);
    if(API_loc_uSunColor >=0) glUniform3f(API_loc_uSunColor, 1.0f, 0.93f, 0.78f);
    if(API_loc_uAmbient  >=0) glUniform3f(API_loc_uAmbient,  0.45f,0.48f, 0.58f);
    if(API_loc_uExposure >=0) glUniform1f(API_loc_uExposure, 0.95f);
    if(locGamma          >=0) glUniform1f(locGamma,           2.2f);
    if(API_loc_uFogColor >=0) glUniform3f(API_loc_uFogColor, 0.55f,0.62f,0.78f);
    if(API_loc_uFogDensity>=0)glUniform1f(API_loc_uFogDensity,0.003f);
    // Shadow defaults — overwritten by API_setShadowParams() each frame
    if(gShadowSceneLoc_strength >=0) glUniform1f(gShadowSceneLoc_strength,  0.97f);
    if(gShadowSceneLoc_bias     >=0) glUniform1f(gShadowSceneLoc_bias,      0.003f);
    if(gShadowSceneLoc_pcfRadius>=0) glUniform1f(gShadowSceneLoc_pcfRadius, 0.5f);  // 0.5 = sharp edges
    if(gShadowSceneLoc_ambFill  >=0) glUniform1f(gShadowSceneLoc_ambFill,   0.6f);
    // Shadow sampler on unit 1
    if(gShadowSceneLoc_shadowMap>=0) glUniform1i(gShadowSceneLoc_shadowMap,1);
    if(gShadowSceneLoc_shadowMap2>=0) glUniform1i(gShadowSceneLoc_shadowMap2,2);   // far cascade on unit 2
    if(gShadowSceneLoc_farOn>=0)      glUniform1f(gShadowSceneLoc_farOn,0.f);      // enabled below once its FBO exists
    if(gShadowSceneLoc_shadowMap3>=0) glUniform1i(gShadowSceneLoc_shadowMap3,3);   // mid cascade on unit 3
    if(gShadowSceneLoc_midOn>=0)      glUniform1f(gShadowSceneLoc_midOn,0.f);      // enabled below once its FBO exists
    if(API_loc_uTex>=0) glUniform1i(API_loc_uTex,0);
    glUseProgram(0);

    // ── Depth pre-pass program (assets/shaders/prepass.*): attributes fixed to aPos = 0, aUV = 2 (DrawCalls.cpp relies on it) ─────────────
    gPrepassProg = 0;
    {
        char* pvs = nullptr; int pvsSz = 0; char* pfs = nullptr; int pfsSz = 0;
        if (FileSystem::readFile("res://shaders/prepass.vert", &pvs, &pvsSz) && FileSystem::readFile("res://shaders/prepass.frag", &pfs, &pfsSz)) {
            GLuint sv = compileShader(GL_VERTEX_SHADER, pvs);
            GLuint sf = compileShader(GL_FRAGMENT_SHADER, pfs);
            if (sv && sf) {
                GLuint pr = glCreateProgram();
                glAttachShader(pr, sv); glAttachShader(pr, sf);
                glBindAttribLocation(pr, 0, "aPos");
                glBindAttribLocation(pr, 2, "aUV");
                glLinkProgram(pr);
                GLint ok = 0; glGetProgramiv(pr, GL_LINK_STATUS, &ok);
                if (ok) {
                    gPrepassProg = pr;
                    gPreLocMVP = glGetUniformLocation(pr, "uMVP");
                    gPreLocCut = glGetUniformLocation(pr, "uAlphaCut");
                    GLint locTex = glGetUniformLocation(pr, "uTex");
                    glUseProgram(pr);
                    if (locTex >= 0)    glUniform1i(locTex, 0);
                    if (gPreLocCut >= 0) glUniform1f(gPreLocCut, 0.01f);   // the scene shader's default alpha test
                    glUseProgram(0);
                    LOGI("Depth pre-pass program ready");
                } else { glDeleteProgram(pr); LOGW("Depth pre-pass program failed to link: pre-pass disabled"); }
            } else LOGW("Depth pre-pass shaders failed to compile: pre-pass disabled");
            if (sv) glDeleteShader(sv);
            if (sf) glDeleteShader(sf);
        } else LOGW("Depth pre-pass shaders missing: pre-pass disabled");
        if (pvs) FileSystem::freeBuffer(pvs);
        if (pfs) FileSystem::freeBuffer(pfs);
    }

    // ── Shadow map FBO (OES_depth_texture) ────────────────────────────────────
    {
        const char* exts = (const char*)glGetString(GL_EXTENSIONS);
        gShadowSupported = exts && (strstr(exts,"GL_OES_depth_texture") ||
                                    strstr(exts,"GL_ANGLE_depth_texture") ||
                                    strstr(exts,"GL_OES_packed_depth_stencil"));
        if (gShadowSupported) {
            // Near cascade resolution from engine_config.toml (shadow.resolution — this key was
            // parsed but never used; the map was hard-wired to 2048). Clamped to what
            // the GPU can actually allocate and to a sane range. gSettings is loaded before
            // API_init() (see onStart()).
            {
                GLint maxTex = 2048; glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maxTex);
                int r = gSettings.loaded ? gSettings.shadow.resolution : 2048;
                if (r < 512)  r = 512;
                if (r > 4096) r = 4096;
                if (r > maxTex) r = maxTex;
                SHADOW_RES = r;
            }
            // Depth texture
            glGenTextures(1,&gShadowTex);
            glBindTexture(GL_TEXTURE_2D,gShadowTex);
            glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT,
                         SHADOW_RES,SHADOW_RES,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,nullptr);
            Prof::registerTexture(gShadowTex,SHADOW_RES,SHADOW_RES,4,false);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            glBindTexture(GL_TEXTURE_2D,0);

            // Dummy RGBA colour attachment (required by some Android drivers)
            static GLuint gShadowColorTex2=0;
            glGenTextures(1,&gShadowColorTex2);
            glBindTexture(GL_TEXTURE_2D,gShadowColorTex2);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,SHADOW_RES,SHADOW_RES,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
            Prof::registerTexture(gShadowColorTex2,SHADOW_RES,SHADOW_RES,4,false);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
            glBindTexture(GL_TEXTURE_2D,0);

            // glGenFramebuffers(1,&gShadowFBO);
            
            if (!CompatRenderer::isEnabled("shadows")) {
                LOGI("Shadows disabled by compat layer");
                gShadowFBO = 0;
                return;
            }
            gShadowFBO = GL_GUARD_FBO("ShadowMap");
            if (!gShadowFBO) {
                LOGE("Shadow FBO creation failed");
                return;
            }
            
            glBindFramebuffer(GL_FRAMEBUFFER,gShadowFBO);
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
                                   GL_TEXTURE_2D,gShadowTex,0);
            glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                                   GL_TEXTURE_2D,gShadowColorTex2,0);
            GLenum status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
            glBindFramebuffer(GL_FRAMEBUFFER,PostFX::MainFB());

            if (status!=GL_FRAMEBUFFER_COMPLETE) {
                LOGE("Shadow FBO incomplete 0x%X — shadows disabled",status);
                glDeleteFramebuffers(1,&gShadowFBO); gShadowFBO=0;
                glDeleteTextures(1,&gShadowTex);     gShadowTex=0;
                gShadowSupported=false;
            } else {
                // Minimal depth-only vertex shader — loaded from assets/shaders/
                char* svsBuf; int svsSz; char* sfsBuf; int sfsSz;
                FileSystem::readFile("res://shaders/shadow.vert", &svsBuf, &svsSz);
                FileSystem::readFile("res://shaders/shadow.frag", &sfsBuf, &sfsSz);
                if (!gGpuSkinAvail) patchBoneVecs(svsBuf);
                const char* svs = svsBuf;
                const char* sfs = sfsBuf;
                GLuint sv3=compileShader(GL_VERTEX_SHADER,svs);
                GLuint sf3=compileShader(GL_FRAGMENT_SHADER,sfs);
                gShadowProg=glCreateProgram();
                glAttachShader(gShadowProg,sv3);
                glAttachShader(gShadowProg,sf3);
                glBindAttribLocation(gShadowProg,0,"aPos");
                glLinkProgram(gShadowProg);
                glDeleteShader(sv3); glDeleteShader(sf3);
                FileSystem::freeBuffer(svsBuf);
                FileSystem::freeBuffer(sfsBuf);
                gShadowLocMVP=glGetUniformLocation(gShadowProg,"uMVP");
                gShLocJoints  = glGetAttribLocation (gShadowProg,"aJoints");
                gShLocWeights = glGetAttribLocation (gShadowProg,"aWeights");
                gShLocBones   = glGetUniformLocation(gShadowProg,"uBones");
                gShLocSkinned = glGetUniformLocation(gShadowProg,"uSkinned");
                gGpuSkinShadowOk = (gShLocJoints>=0 && gShLocWeights>=0 && gShLocBones>=0 && gShLocSkinned>=0);
                if (!gGpuSkinShadowOk) LOGW("GPU skinning: shadow program lacks skinning inputs - skinned characters won't cast shadows while GPU skinning is on");
                // Bind shadow texture to unit 1 in scene shader
                glUseProgram(API_gProg);
                if(gShadowSceneLoc_shadowMap>=0)
                    glUniform1i(gShadowSceneLoc_shadowMap,1);
                glUseProgram(0);
                LOGI("Shadow FBO ready: %dx%d FBO=%u Tex=%u",SHADOW_RES,SHADOW_RES,gShadowFBO,gShadowTex);

                // ── Mid cascade FBO: between the near and far maps (engine_config.toml shadow.midRadius / midResolution / midBias) ──
                {
                    const float midR = gSettings.loaded ? gSettings.shadow.midRadius : 70.f;
                    if (midR > 0.f) {
                        int mr = gSettings.loaded ? gSettings.shadow.midResolution : 1024;
                        GLint maxTex = 2048; glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
                        if (mr < 256) mr = 256;
                        if (mr > 2048) mr = 2048;
                        if (mr > maxTex) mr = maxTex;
                        gShadowRes3 = mr;
                        gShadowMidReady = createCascadeTargets(mr, "ShadowMapMid", gShadowFBO3, gShadowTex3, gShadowColorTex3);
                        if (gShadowMidReady) {
                            gMidRadiusUsed = midR;
                            const float wb = gSettings.loaded ? gSettings.shadow.midBias : 0.15f;
                            gMidBiasNorm = wb / (midR * 5.f);          // the mid ortho depth range is [0.1, midR*5]
                            glUseProgram(API_gProg);
                            if (gShadowSceneLoc_midTexel>=0) glUniform1f(gShadowSceneLoc_midTexel, 1.f/(float)mr);
                            if (gShadowSceneLoc_midBias>=0)  glUniform1f(gShadowSceneLoc_midBias,  gMidBiasNorm);
                            if (gShadowSceneLoc_midOn>=0)    glUniform1f(gShadowSceneLoc_midOn,    1.f);
                            glUseProgram(0);
                            LOGI("Mid shadow cascade ready: %dx%d radius=%.0f m bias=%.2f m", mr, mr, midR, wb);
                        }
                    }
                }

                // ── Far cascade FBO (see the gShadowFBO2 comment up top) ───────────
                glUseProgram(API_gProg);
                if (gShadowSceneLoc_texel>=0) glUniform1f(gShadowSceneLoc_texel, 1.f/(float)SHADOW_RES);
                glUseProgram(0);
                const float farR = gSettings.loaded ? gSettings.shadow.farRadius : 160.f;
                if (farR > 0.f) {
                    int fr = gSettings.loaded ? gSettings.shadow.farResolution : 1024;
                    GLint maxTex = 2048; glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maxTex);
                    if (fr < 256) fr = 256;
                    if (fr > 2048) fr = 2048;
                    if (fr > maxTex) fr = maxTex;
                    gShadowRes2 = fr;

                    glGenTextures(1,&gShadowTex2);
                    glBindTexture(GL_TEXTURE_2D,gShadowTex2);
                    glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT,
                                 fr,fr,0,GL_DEPTH_COMPONENT,GL_UNSIGNED_INT,nullptr);
                    Prof::registerTexture(gShadowTex2,fr,fr,4,false);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
                    glGenTextures(1,&gShadowColorTex2b);
                    glBindTexture(GL_TEXTURE_2D,gShadowColorTex2b);
                    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,fr,fr,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
                    Prof::registerTexture(gShadowColorTex2b,fr,fr,4,false);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
                    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                    glBindTexture(GL_TEXTURE_2D,0);

                    gShadowFBO2 = GL_GUARD_FBO("ShadowMapFar");
                    if (gShadowFBO2) {
                        glBindFramebuffer(GL_FRAMEBUFFER,gShadowFBO2);
                        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,
                                               GL_TEXTURE_2D,gShadowTex2,0);
                        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,
                                               GL_TEXTURE_2D,gShadowColorTex2b,0);
                        GLenum st2=glCheckFramebufferStatus(GL_FRAMEBUFFER);
                        glBindFramebuffer(GL_FRAMEBUFFER,PostFX::MainFB());
                        gShadowFarReady = (st2==GL_FRAMEBUFFER_COMPLETE);
                        if (!gShadowFarReady) {
                            LOGE("Far shadow FBO incomplete 0x%X — far cascade disabled",st2);
                            glDeleteFramebuffers(1,&gShadowFBO2); gShadowFBO2=0;
                        }
                    } else {
                        LOGE("Far shadow FBO creation failed — far cascade disabled");
                    }
                    if (!gShadowFarReady) {
                        if (gShadowTex2)       { glDeleteTextures(1,&gShadowTex2);       gShadowTex2=0; }
                        if (gShadowColorTex2b) { glDeleteTextures(1,&gShadowColorTex2b); gShadowColorTex2b=0; }
                    } else {
                        gFarRadiusUsed = farR;
                        // World-space bias (engine_config.toml shadow.farBias) -> normalised depth:
                        // the far ortho depth range is [0.1, farR*5].
                        const float wb = gSettings.loaded ? gSettings.shadow.farBias : 0.5f;
                        gFarBiasNorm = wb / (farR * 5.f);
                        glUseProgram(API_gProg);
                        if (gShadowSceneLoc_farTexel>=0) glUniform1f(gShadowSceneLoc_farTexel, 1.f/(float)fr);
                        if (gShadowSceneLoc_farBias>=0)  glUniform1f(gShadowSceneLoc_farBias,  gFarBiasNorm);
                        if (gShadowSceneLoc_farOn>=0)    glUniform1f(gShadowSceneLoc_farOn,    1.f);
                        glUseProgram(0);
                        LOGI("Far shadow cascade ready: %dx%d radius=%.0f m bias=%.2f m",
                             fr,fr,farR,wb);
                    }
                }
            }
        } else {
            LOGW("OES_depth_texture not supported — shadows disabled");
        }
    }    /*  (inside-out UV sphere) ────────────────────────────────── */
    {
        char* skyVSBuf; int skyVSSz; char* skyFSBuf; int skyFSSz;
        FileSystem::readFile("res://shaders/sky.vert", &skyVSBuf, &skyVSSz);
        FileSystem::readFile("res://shaders/sky.frag", &skyFSBuf, &skyFSSz);
        const char* skyVS = skyVSBuf;
        const char* skyFS = skyFSBuf;
        gSkyProg = ProgramCache_getProgram(skyVS, skyFS, "sky");
        if (!gSkyProg) {
            GLuint sv2=compileShader(GL_VERTEX_SHADER,skyVS);
            GLuint sf2=compileShader(GL_FRAGMENT_SHADER,skyFS);
            gSkyProg=glCreateProgram();
            glAttachShader(gSkyProg,sv2); glAttachShader(gSkyProg,sf2);
            glBindAttribLocation(gSkyProg,0,"aPos");
            glLinkProgram(gSkyProg);
            glDeleteShader(sv2); glDeleteShader(sf2);
        }
        FileSystem::freeBuffer(skyVSBuf);
        FileSystem::freeBuffer(skyFSBuf);
        gSkyLocVP  =glGetUniformLocation(gSkyProg,"uVP");
        gSkyLocTex =glGetUniformLocation(gSkyProg,"uTex");
        gSkyLocPos =glGetAttribLocation (gSkyProg,"aPos");
        gSkyLocSunDir =glGetUniformLocation(gSkyProg,"uSunDir");
        gSkyLocSunCol =glGetUniformLocation(gSkyProg,"uSunColor");
        gSkyLocFog    =glGetUniformLocation(gSkyProg,"uFogColor");
        gSkyLocHaze   =glGetUniformLocation(gSkyProg,"uSkyHaze");
        gSkyLocSunSize=glGetUniformLocation(gSkyProg,"uSunSize");
        gSkyLocSunGlow=glGetUniformLocation(gSkyProg,"uSunGlow");

        // Generate inside-out UV sphere (stacks × slices)
        const int STACKS=18, SLICES=36;
        // Each quad = 2 tris, stacks×slices quads
        int nVerts=STACKS*SLICES*6;
        float* sv = MM_ALLOC_T(float, nVerts*3); int svi=0;
        const float PI=3.14159265f;
        for(int st=0;st<STACKS;st++){
            float phi0=PI*(float)st    /STACKS - PI/2.f;
            float phi1=PI*(float)(st+1)/STACKS - PI/2.f;
            for(int sl=0;sl<SLICES;sl++){
                float th0=2.f*PI*(float)sl    /SLICES;
                float th1=2.f*PI*(float)(sl+1)/SLICES;
                // 4 corners of quad
                float pts[4][3]={
                    {cosf(phi0)*cosf(th0), sinf(phi0), cosf(phi0)*sinf(th0)},
                    {cosf(phi0)*cosf(th1), sinf(phi0), cosf(phi0)*sinf(th1)},
                    {cosf(phi1)*cosf(th1), sinf(phi1), cosf(phi1)*sinf(th1)},
                    {cosf(phi1)*cosf(th0), sinf(phi1), cosf(phi1)*sinf(th0)}
                };
                // Inside-out: flip winding (1,0,3, 1,3,2)
                int ord[6]={1,0,3,1,3,2};
                for(int i=0;i<6;i++){
                    sv[svi++]=pts[ord[i]][0];
                    sv[svi++]=pts[ord[i]][1];
                    sv[svi++]=pts[ord[i]][2];
                }
            }
        }
        gSkyVertCount=nVerts;
        glGenBuffers(1,&gSkyVBO); glBindBuffer(GL_ARRAY_BUFFER,gSkyVBO);
        glBufferData(GL_ARRAY_BUFFER,nVerts*3*(int)sizeof(float),sv,GL_STATIC_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER,0); MM_FREE(sv);
    }
}


// Frees everything a SCENE owns on the GPU/CPU side (every mesh with its buffers, textures, skeleton and collision triangles, the
// static batch and the skybox) but keeps the renderer itself (programs, white texture, sky dome): the next scene can be loaded
// straight away. API_destroy() = this + the renderer.
void API_unloadScene() {
    for(int i=0;i<gMeshCount;i++){
        Mesh* m=&gMeshes[i];
        if(m->vbo)    glDeleteBuffers(1,&m->vbo);
        if(m->dynVBO) glDeleteBuffers(1,&m->dynVBO);
        if(m->skinVBO) { glDeleteBuffers(1,&m->skinVBO); m->skinVBO=0; }
        if(m->skinIBO) { glDeleteBuffers(1,&m->skinIBO); m->skinIBO=0; }
        if(m->ctris)  { MM_FREE(m->ctris); m->ctris=nullptr; }
        if(m->cpuVerts) { MM_FREE(m->cpuVerts); m->cpuVerts=nullptr; }
        if(m->skinVerts) { MM_FREE(m->skinVerts); m->skinVerts=nullptr; }
        if(m->skinnedOut) { MM_FREE(m->skinnedOut); m->skinnedOut=nullptr; }
        if(m->animator) { Anim3D::freeSkeleton(m->skeleton); MM_FREE(m->animator); m->animator=nullptr; }
        for(int j=0;j<m->matCount;j++)
            if(m->mats[j].tex) glDeleteTextures(1,&m->mats[j].tex);
    }
    gMeshCount=0;
    API_clearBatch();
    API_clearSkybox();
}

void API_destroy() {
    API_unloadScene();
    if(API_gWhiteTex) { glDeleteTextures(1,&API_gWhiteTex);  API_gWhiteTex=0; }
    if(API_gProg)     { glDeleteProgram(API_gProg);           API_gProg=0;     }
    if(gSkyVBO)       { glDeleteBuffers(1,&gSkyVBO);          gSkyVBO=0; }
    if(gSkyProg)      { glDeleteProgram(gSkyProg);            gSkyProg=0; }
    // Staging buffers are arena-allocated — just null the pointers
    stgPos=nullptr; stgUV=nullptr; stgNorm=nullptr; stgVert=nullptr;
}

