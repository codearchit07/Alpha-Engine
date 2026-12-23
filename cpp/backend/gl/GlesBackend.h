// backend/gl/GlesBackend.h — OpenGL ES 2 implementation of IGfxBackend (Stage 9). Includes shared/graphics only (check B3); the GL
// header is included by the .cpp. All methods run on the GL thread with the context current (the IGfxBackend contract); nothing here
// touches EGL: the host presents the frame through GlesBackendConfig::present.
//
// 9.1: context lifecycle, textures, geometry buffers, frame/pass bookkeeping and plan accounting.
// 9.2: UI segments are drawn with the legacy UI shaders (GlesUiShaders.h, identical to core/Batch.cpp; tools/check_gl_shader_parity.py).
// 9.3b: execute(FramePlan v5) renders Shadow and Scene passes with the legacy 3D shaders (GlesSceneShaders.h, generated verbatim from
// assets/shaders by tools/gen_gl_scene_shaders.py; tools/check_gl_scene_shader_parity.py). Unskinned draws only: a kMatSkinned draw is
// counted (stats().sceneSkinnedSkipped) and not drawn until 9.3c. drawBatch (the old per-frame path) still only validates and counts.
// stats().drawRequestsNotDrawn = draws accepted but not rendered (skinned, missing resource/program/env, shadows unsupported).
// Shadow pass: the cascade's depth FBO (depth texture + RGBA colour, as legacy), viewport = its size, depth mask on, colour mask off,
// depth clear, front-face culling, polygon offset 1,1, programs "Shadow". Scene pass: depth test LEQUAL, back-face culling CCW; the opaque
// phase writes depth with blending off, the alpha phase (kMatPhaseAlpha) blends SRC_ALPHA/ONE_MINUS_SRC_ALPHA with the depth mask off (the
// legacy renderer has NO blended phase: this state is this backend's decision). The first Scene pass of a plan clears depth. Variant per
// draw: modelIndex < 0 and no alpha test (no flag, alphaCut 0): static; modelIndex < 0 with alpha test: foliage (baked); else full. With
// BackendOptions::shaderVariants == 0 every draw uses the full program (legacy render.shaderVariants = false). The framebuffer and viewport
// bound when execute() starts are restored when it ends. Shadow maps sit on units 1 (near), 2 (far), 3 (mid) and are unbound again.
//
// UI pass state: beginPass(Ui) sets depth/cull/stencil/scissor off and alpha blending; each segment applies its entry state, then its
// commands (clip rects are top-left px, converted to GL's bottom-left origin and clamped to the frame; an empty clip clips everything);
// endPass(Ui) leaves a defined state (scissor off, alpha blend on, our attribute arrays off, program 0, array buffer 0). Nothing else is
// restored: like the legacy renderers, the UI owns the GL state during its pass.
//
// GL hygiene (the legacy renderer shares the context): every resource call clears stale errors first, restores the texture / array-buffer
// bindings and the unpack alignment it touched, and never leaves an error pending.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include "shared/graphics/FramePlan.h"
#include "shared/graphics/IGfxBackend.h"

namespace gfx { namespace gl {

struct GlesBackendConfig {
    std::function<void()> present;   // called from finishFrame(): swap buffers / fence. Empty = nothing to present (offscreen, tests)
};

struct GlesBackendStats {
    uint32_t contextsCreated = 0, contextsLost = 0;
    uint32_t texturesLive = 0, geometriesLive = 0;
    uint32_t texturesCreated = 0, geometriesCreated = 0, createsFailed = 0;
    uint32_t unknownDestroys = 0;           // destroy of an id this backend does not hold (stale after a context loss, or a bug upstream)
    uint32_t foreignErrorsCleared = 0;      // GL errors that were already pending when a backend call started (not ours)
    uint32_t mipmapsSkippedNpot = 0;        // mipmaps requested for a non power of two texture (ES2 cannot): sampled without them
    uint32_t framesBegun = 0, plansExecuted = 0, planDraws = 0, planUnknownRefs = 0;
    uint32_t passMisuse = 0;                // beginPass inside a pass, endPass of another kind, pass call outside a frame
    uint32_t uiSegmentsSeen = 0, uiSegmentsMalformed = 0;
    uint32_t drawRequestsNotDrawn = 0;      // draw requests accepted but not rendered (scene draws until 9.3; UI segments only if the UI program failed)
    uint32_t uiSegmentsDrawn = 0, uiDrawCalls = 0, uiVerticesDrawn = 0;
    uint64_t uiBytesUploaded = 0;
    uint32_t uiDrawsSkippedTexture = 0;     // a Draw command named a texture this backend does not hold (destroyed / foreign): skipped, never drawn with another texture
    uint32_t uiSegmentsNoProgram = 0, uiProgramFailures = 0, uiGlErrors = 0;
    // 9.3b
    uint32_t scenePassesDrawn = 0, shadowPassesDrawn = 0;
    uint32_t sceneDrawCalls = 0, shadowDrawCalls = 0;
    uint64_t sceneVerticesDrawn = 0, shadowVerticesDrawn = 0;
    uint32_t sceneSkinnedSkipped = 0;       // kMatSkinned draws: 9.3c
    uint32_t sceneSkippedResource = 0;      // geometry or texture not held by this backend (never drawn with another resource)
    uint32_t sceneSkippedNoProgram = 0;     // the scene/shadow program failed to build
    uint32_t sceneSkippedNoEnv = 0;         // a pass without the environment it needs (the extension prevents it; counted, never guessed)
    uint32_t shadowSkippedUnsupported = 0;  // no depth-texture extension / FBO failed / target size unusable
    uint32_t sceneProgramFailures = 0, variantFallbacks = 0, shadowTargetsCreated = 0, shadowTargetsFailed = 0, shadowTargetsLive = 0;
    // 9.3c
    uint32_t sceneSkinnedDrawn = 0, shadowSkinnedDrawn = 0;
    uint32_t sceneSkippedPalette = 0;       // skinned draw with a palette that does not fit (range, not 3 rows per bone, more than kMaxBoneVecs)
    uint32_t sceneSkippedSkinUnavailable = 0;   // this GPU cannot hold the bone array (program linked only with it shrunk) or the program has no skin inputs
    uint32_t repeatSkippedNpot = 0;         // textures that asked for GL_REPEAT but are not power of two (clamped)
    // contract v7: Sky passes (plan draws of a Sky pass also count in planDrawsRendered / drawRequestsNotDrawn)
    uint32_t skyPassesDrawn = 0, skyDrawCalls = 0, skySkippedNoEnv = 0, skySkippedNoProgram = 0, skySkippedResource = 0;
    uint64_t skyVerticesDrawn = 0;
    uint32_t drawsSkippedInstancingUnavailable = 0;   // category 3 (v10): an instanced draw on a backend without instancing (or without the foliage program's instance inputs); the adapter bakes instead
    uint32_t instancedDrawCalls = 0; uint64_t instancesDrawn = 0; uint64_t instancedVerticesDrawn = 0;   // v10: also counted in sceneDrawCalls / sceneVerticesDrawn / planDrawsRendered
    uint32_t postFramesComposited = 0, postTargetBuilds = 0, postDisabled = 0, postPassesIgnored = 0;   // contract v9 (stage 9.7): composites done, scene-target (re)builds, latches (failures), Post passes not applied
    uint32_t sceneProgramsBuilt = 0, sceneGlErrors = 0, planDrawsRendered = 0;   // planDrawsRendered: plan draws that reached glDrawArrays (shadow + scene)
    // contract v8 (stage 9.5): execution-time skips of draws the contract accepted. One disjoint reason per skipped draw (this block, plus the 9.x counters
    // above); every skip also adds one to drawRequestsNotDrawn (an aggregate that UI segments and drawBatch also feed). A skip uses no fallback pipeline,
    // resource or state, issues no GL call and changes no tracked state. Never a submit-time reject (those are IGraphicsService::recentRejects).
    uint32_t planDrawsNoContext = 0;                // category 0: plan draws that arrived while no context was current
    uint32_t drawsSkippedInvalid = 0;               // category 2: structurally invalid for its pass (hand-built or corrupted plan; the extension never produces one)
    uint32_t drawsSkippedSkinnedStreamNotImplemented = 0;   // category 3, first: a skinned Lit stream draw
    uint32_t drawsSkippedLitStreamNotImplemented = 0;       // category 3, second: a static Lit stream draw
    uint32_t streamDrawsSkippedUpload = 0;          // category 8: the stream upload failed
    uint32_t streamsUploaded = 0, streamUploadFailures = 0; uint64_t streamBytesUploaded = 0;
    uint32_t unlitDrawCalls = 0; uint64_t unlitVerticesDrawn = 0;   // Unlit draws also count in sceneDrawCalls / sceneVerticesDrawn / planDrawsRendered
    uint32_t flatDrawCalls = 0; uint64_t flatVerticesDrawn = 0;     // stage 9.6: Flat line draws (same aggregates as Unlit)
};

class GlesBackend final : public IGfxBackend {
public:
    explicit GlesBackend(GlesBackendConfig cfg = GlesBackendConfig());
    ~GlesBackend() override;     // releases GL objects if a context is still current (GL thread)
    GlesBackend(const GlesBackend&) = delete;
    GlesBackend& operator=(const GlesBackend&) = delete;

    bool contextCreated(const BackendOptions& opts, Caps& caps) override;
    // v10: an optional resolver for GL entry points that are not in the GLES2 link set (glVertexAttribDivisor / glDrawArraysInstanced, core in ES 3 or EXT/ANGLE
    // extensions). On Android pass eglGetProcAddress. Without one the backend reports Caps::instancing = false and skips instanced draws by name.
    typedef void* (*ProcLoader)(const char* name);
    void setProcLoader(ProcLoader loader) { procLoader_ = loader; }
    void contextLost() override;
    uint32_t reconfigure(const BackendOptions& opts) override;
    BackendResourceId createTexture(const TextureDesc& desc, const PixelBlock& pixels) override;
    void destroyTexture(BackendResourceId id) override;
    BackendResourceId createGeometry(const GeometryDesc& desc, const GeometryBlock& data) override;
    void destroyGeometry(BackendResourceId id) override;
    void beginFrame(uint32_t width, uint32_t height) override;
    void beginPass(PassKind pass) override;
    void drawBatch(PassKind pass, const BackendDrawItem* items, uint32_t count) override;
    void drawUi(const UiSegment& segment) override;
    void endPass(PassKind pass) override;
    void endFrame() override;
    void execute(const FramePlan& plan) override;
    uint32_t planContractVersion() const override;
    void finishFrame() override;

    const GlesBackendStats& stats() const { return stats_; }
    int effectiveMaxTextureSize() const { return maxTex_; }
    bool uiReady() const { return uiReady_; }
    const std::string& lastBuildLog() const { return buildLog_; }   // compile/link log of the last failed UI program build
    const std::string& lastSceneBuildLog() const { return sceneLog_; }   // same for the scene / shadow programs
    bool shadowsSupported() const { return shadowSupported_; }
    bool skinAvailable() const { return skinAvailable_; }          // false once a program had to be linked with the bone array shrunk (legacy rule)
    uint32_t shadowTargetSize(uint32_t cascade) const { return cascade < kShadowCascades ? shadow_[cascade].size : 0; }

private:
    struct TexRec { unsigned name = 0; uint32_t w = 0, h = 0; PixelFormat format = PixelFormat::RGBA8; };
    struct GeoRec { unsigned name = 0; uint32_t vertices = 0; GeometryLayout layout = GeometryLayout::PosNormalUv8; };
    // ---- 9.3b scene / shadow
    enum SceneProg { kProgFull = 0, kProgStatic, kProgFoliage, kProgShadow, kProgSky, kProgUnlit, kProgFlat, kProgCount };
    struct Prog {
        unsigned id = 0; bool tried = false;
        int aColor = -1;                                                // contract v8: the Unlit program's vertex colour
        int aPos = -1, aNorm = -1, aUV = -1, uMVP = -1, uModel = -1, uTex = -1, uTint = -1, uAlphaCut = -1;
        int aInstPos = -1, aInstRot = -1;                              // v10: the foliage program's per-instance inputs (-1 = the program cannot instance)
        int aJoints = -1, aWeights = -1, uBones = -1, uSkinned = -1;   // 9.3c: GPU skinning (full and shadow programs); -1 = this program cannot skin
        bool alphaOut = false;                                          // uAlphaOut as last set (1 = the alpha phase writes the texture alpha)
        bool skinState = false, skinAttrOn = false;                      // uSkinned as last set / joint+weight arrays enabled
        std::unordered_map<std::string, int> uni;       // every uniform of the program by name (env upload; arrays by base name)
        uint64_t envSerial = 0; float lastCut = -1.f;   // which env upload this program holds, and the alpha cut it was last given
    };
    struct ShadowTarget { unsigned fbo = 0, depthTex = 0, colorTex = 0; uint32_t size = 0, failedSize = 0; };
    bool buildSceneProgram(SceneProg which);
    unsigned linkScene(const char* vs, const char* fs, const char* name);   // 0 on failure (log in sceneLog_)
    Prog* sceneProgram(SceneProg which);                // builds on first use; nullptr = failed (counted once)
    bool ensureShadowTarget(uint32_t cascade, uint32_t wantedSize);
    void releaseShadowTarget(ShadowTarget& t);
    void releaseScene();                                // GL calls: only with the context current
    void uploadEnv(Prog& p, const SceneEnv& env);
    void runShadowPass(const FramePlan& plan, const PassPlan& pass);
    void runScenePass(const FramePlan& plan, const PassPlan& pass);
    void runSkyPass(const FramePlan& plan, const PassPlan& pass);   // contract v7
    // contract v8 (stage 9.5): ordered, single-function classification of one draw (see GraphicsContract_v8_Review.md 4b); evaluated before any GL call.
    enum class Disp { Execute, Invalid, SkinnedStreamNotImplemented, LitStreamNotImplemented };
    Disp classifyDraw(const FramePlan& plan, PassKind kind, const DrawCmd& d) const;
    void countSkip(Disp d);                                          // one reason counter + drawRequestsNotDrawn
    bool drawUnlit(const FramePlan& plan, const SceneEnv& env, const DrawCmd& d);   // false = skipped (counted)
    bool drawInstanced(const FramePlan& plan, const SceneEnv& env, const DrawCmd& d);   // v10: instanced Lit mesh draw (foliage); false = skipped (counted)
    bool drawFlat(const FramePlan& plan, const SceneEnv& env, const DrawCmd& d);    // stage 9.6: Pos3 lines in one colour; false = skipped (counted)
    bool uploadStreams(const FramePlan& plan);                       // once per execute(), before the first surviving stream draw
    void ensureSceneWhite();                                         // the 1x1 white texture untextured draws use
    bool buildUi();                     // program, vertex buffer, white texture; false = UI disabled (counted), the context stays usable
    void releaseUi();                   // GL calls: only with the context current
    void applyBlend(UiBlend b);
    void applyClip(bool enabled, const ClipRect& c);
    void dropAllResources();            // the GL names died with their context: forget them without calling GL
    void clearPendingErrors();          // counts foreign errors
    bool glClean();                     // drains the error queue; true when it was empty
    void recomputeLimit();
    BackendResourceId newId();

    GlesBackendConfig cfg_;
    GlesBackendStats stats_;
    BackendOptions opts_;
    bool current_ = false, frameOpen_ = false, passOpen_ = false;
    PassKind pass_ = PassKind::Scene;
    uint32_t frameW_ = 0, frameH_ = 0;
    int glMaxTex_ = 0, maxTex_ = 0;
    bool uiReady_ = false;
    unsigned uiProgram_ = 0, uiVbo_ = 0, whiteTex_ = 0;
    int aPos_ = -1, aUV_ = -1, aLocalPos_ = -1, aHalfSize_ = -1, aColor_ = -1, aMode_ = -1, aRadius_ = -1, uScreen_ = -1, uTex_ = -1;
    std::string buildLog_, sceneLog_;
    Prog prog_[kProgCount];
    ShadowTarget shadow_[kShadowCascades];
    unsigned sceneWhite_ = 0;
    unsigned streamVbo_ = 0;            // contract v8: the one streaming vertex buffer (created on first use, replaced once per execute)
    enum class StreamUp : uint8_t { NotTried, Ok, Failed } streamUp_ = StreamUp::NotTried;
    // contract v9 (stage 9.7): post effects. The scene target, two quarter-resolution bloom targets and four programs belong to the backend; any failure latches
    // postDead_ for the context (frames then draw straight to the host framebuffer exactly as in v8), like the legacy PostFX::fail().
    struct PostHalf { unsigned fbo = 0, tex = 0; int w = 0, h = 0; };
    struct PostRes {
        unsigned sceneFbo = 0, sceneTex = 0, sceneDepth = 0, vbo = 0; int w = 0, h = 0; PostHalf a, b;
        unsigned prog[4] = {0, 0, 0, 0};   // bright, blur, composite, composite-lean (optional)
        std::unordered_map<std::string, int> uni[4];
    } post_;
    ProcLoader procLoader_ = nullptr;
    typedef void (*PfnDivisor)(unsigned, unsigned);
    typedef void (*PfnDrawInstanced)(unsigned, int, int, int);
    PfnDivisor fnDivisor_ = nullptr; PfnDrawInstanced fnDrawInstanced_ = nullptr; bool instancing_ = false;
    bool postDead_ = false, postActive_ = false, postShadersTried_ = false;
    bool postBegin(const PostEnv& pe, const int vp[4]);
    void postEnd(const PostEnv& pe, const int vp[4], int hostFbo);
    bool postBuildShaders();
    bool postBuildTargets(int w, int h);
    void postFreeTargets(bool deleteGl);
    void postDrawTri();
    void postLatch(const char* why);
    bool shadowSupported_ = false, sceneDepthCleared_ = false, skinAvailable_ = true;
    uint64_t envSerial_ = 0;
    int mainFbo_ = 0;                   // the framebuffer bound when execute() started (shadow passes return to it)
    int mainVp_[4] = {0, 0, 0, 0};      // ... and its viewport (a shadow pass changes it; the scene pass after it must draw with the host's)
    uint64_t nextId_ = 1;               // ids are never GL names: a recycled GL name can never alias an old id
    std::unordered_map<uint64_t, TexRec> textures_;
    std::unordered_map<uint64_t, GeoRec> geometries_;
};

}}  // namespace gfx::gl
