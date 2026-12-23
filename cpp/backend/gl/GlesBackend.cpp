#include "backend/gl/GlesBackend.h"
#include <GLES2/gl2.h>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include "shared/graphics/FramePlan.h"
#include "shared/graphics/GfxUi.h"
#include "backend/gl/GlesSceneShaders.h"
#include "backend/gl/GlesPostShaders.h"
#include "backend/gl/GlesUiShaders.h"

namespace gfx { namespace gl {

namespace {
bool isPow2(uint32_t v) { return v && (v & (v - 1)) == 0; }
}

GlesBackend::GlesBackend(GlesBackendConfig cfg) : cfg_(std::move(cfg)) {}

GlesBackend::~GlesBackend() {
    if (!current_) return;
    releaseUi();
    releaseScene();
    for (auto& kv : textures_) { const GLuint n = kv.second.name; glDeleteTextures(1, &n); }
    for (auto& kv : geometries_) { const GLuint n = kv.second.name; glDeleteBuffers(1, &n); }
}

BackendResourceId GlesBackend::newId() { return BackendIdAccess::make(nextId_++); }

void GlesBackend::clearPendingErrors() {
    for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) ++stats_.foreignErrorsCleared;
}
bool GlesBackend::glClean() {
    bool clean = true;
    for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) clean = false;
    return clean;
}
void GlesBackend::dropAllResources() {
    uiReady_ = false; uiProgram_ = 0; uiVbo_ = 0; whiteTex_ = 0;      // their context is gone: forget, do not delete
    for (Prog& p : prog_) p = Prog();
    for (ShadowTarget& t : shadow_) t = ShadowTarget();
    post_ = PostRes(); postDead_ = false; postActive_ = false; postShadersTried_ = false;   // names are gone with the context; a new context may succeed where this one failed
    sceneWhite_ = 0; streamVbo_ = 0; streamUp_ = StreamUp::NotTried; sceneDepthCleared_ = false; stats_.shadowTargetsLive = 0; skinAvailable_ = true;   // a new context may differ: skinning is decided again by the first program link
    textures_.clear(); geometries_.clear();
    stats_.texturesLive = 0; stats_.geometriesLive = 0;
}
void GlesBackend::recomputeLimit() {
    maxTex_ = glMaxTex_;
    if (opts_.maxTextureSize > 0) maxTex_ = std::min(maxTex_, opts_.maxTextureSize);
}

// ---------------------------------------------------------------- context
bool GlesBackend::contextCreated(const BackendOptions& opts, Caps& caps) {
    if (current_) { dropAllResources(); }          // a new context while one was current: the old names belong to a context that is gone
    current_ = false; frameOpen_ = false; passOpen_ = false;
    clearPendingErrors();
    GLint maxTex = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    if (!glClean() || maxTex <= 0) return false;
    glMaxTex_ = int(maxTex); opts_ = opts; recomputeLimit();
    current_ = true; ++stats_.contextsCreated;
    { const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));   // legacy's condition (RenderInit.cpp)
      shadowSupported_ = ext && (std::strstr(ext, "GL_OES_depth_texture") || std::strstr(ext, "GL_ANGLE_depth_texture") || std::strstr(ext, "GL_OES_packed_depth_stencil")); }
    {   // v10: instancing = ES 3 or EXT/ANGLE_instanced_arrays AND both entry points resolved (legacy Foliage.cpp probeInstancing)
        instancing_ = false; fnDivisor_ = nullptr; fnDrawInstanced_ = nullptr;
        if (procLoader_) {
            const char* ver = reinterpret_cast<const char*>(glGetString(GL_VERSION)); const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
            const bool es3 = ver && std::strstr(ver, "OpenGL ES 3") != nullptr;
            const bool hasExt = ext && (std::strstr(ext, "GL_EXT_instanced_arrays") || std::strstr(ext, "GL_ANGLE_instanced_arrays"));
            if (es3 || hasExt) {
                for (const char* n : {"glVertexAttribDivisor", "glVertexAttribDivisorEXT", "glVertexAttribDivisorANGLE"}) if (!fnDivisor_) fnDivisor_ = reinterpret_cast<PfnDivisor>(procLoader_(n));
                for (const char* n : {"glDrawArraysInstanced", "glDrawArraysInstancedEXT", "glDrawArraysInstancedANGLE"}) if (!fnDrawInstanced_) fnDrawInstanced_ = reinterpret_cast<PfnDrawInstanced>(procLoader_(n));
            }
            instancing_ = fnDivisor_ != nullptr && fnDrawInstanced_ != nullptr;
        }
        caps.instancing = instancing_;
    }
    uiReady_ = buildUi();                                        // a UI build failure disables the UI only (counted, see lastBuildLog)
    caps.ready = true;
    caps.maxTextureSize = maxTex_;
    caps.maxAtlasSize = std::min(caps.maxAtlasSize > 0 ? caps.maxAtlasSize : 512, maxTex_);
    return true;
}

void GlesBackend::contextLost() {
    dropAllResources();
    if (current_) ++stats_.contextsLost;
    current_ = false; frameOpen_ = false; passOpen_ = false; glMaxTex_ = 0; maxTex_ = 0;
}

uint32_t GlesBackend::reconfigure(const BackendOptions& o) {
    if (!current_) return kEffectNone;
    uint32_t eff = kEffectNone;
    if (o.shaderVariants != opts_.shaderVariants || o.shadowFilterTaps != opts_.shadowFilterTaps) eff |= kEffectPrograms;
    if (o.maxTextureSize != opts_.maxTextureSize) eff |= kEffectTextures;
    opts_ = o; recomputeLimit();
    return eff;
}

// ---------------------------------------------------------------- textures
BackendResourceId GlesBackend::createTexture(const TextureDesc& d, const PixelBlock& px) {
    auto fail = [&]() { ++stats_.createsFailed; return BackendResourceId(); };
    if (!current_) return fail();
    if (d.width == 0 || d.height == 0 || int(d.width) > maxTex_ || int(d.height) > maxTex_) return fail();
    if (!px.data || px.width != d.width || px.height != d.height || px.format != d.format) return fail();
    clearPendingErrors();
    GLint prevTex = 0, prevAlign = 4;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
    GLuint name = 0;
    glGenTextures(1, &name);
    const bool genClean = glClean();                                           // always drain: a failed generate must not leave its error pending
    if (!name || !genClean) { if (name) { glDeleteTextures(1, &name); glClean(); } return fail(); }
    const GLenum fmt = d.format == PixelFormat::R8 ? GL_ALPHA : GL_RGBA;      // R8 = the legacy 8-bit alpha atlas (the UI text shader samples .a)
    const bool wantMips = d.mipmaps, pot = isPow2(d.width) && isPow2(d.height), mips = wantMips && pot;
    if (wantMips && !pot) ++stats_.mipmapsSkippedNpot;
    glBindTexture(GL_TEXTURE_2D, name);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GLint(fmt), GLsizei(d.width), GLsizei(d.height), 0, fmt, GL_UNSIGNED_BYTE, px.data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, d.linearFilter ? (mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR) : (mips ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, d.linearFilter ? GL_LINEAR : GL_NEAREST);
    const bool repeat = d.wrapRepeat && pot;                                   // GL_REPEAT needs a power-of-two texture on ES2; everything else clamps
    if (d.wrapRepeat && !pot) ++stats_.repeatSkippedNpot;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    if (mips) glGenerateMipmap(GL_TEXTURE_2D);
    const bool ok = glClean();
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
    glBindTexture(GL_TEXTURE_2D, GLuint(prevTex));
    if (!ok) { glDeleteTextures(1, &name); glClean(); return fail(); }
    TexRec r; r.name = name; r.w = d.width; r.h = d.height; r.format = d.format;
    const BackendResourceId id = newId();
    textures_[BackendIdAccess::raw(id)] = r;
    ++stats_.texturesCreated; stats_.texturesLive = uint32_t(textures_.size());
    return id;
}

void GlesBackend::destroyTexture(BackendResourceId id) {
    auto it = textures_.find(BackendIdAccess::raw(id));
    if (it == textures_.end()) { ++stats_.unknownDestroys; return; }
    if (current_) { const GLuint n = it->second.name; glDeleteTextures(1, &n); }
    textures_.erase(it);
    stats_.texturesLive = uint32_t(textures_.size());
}

// ---------------------------------------------------------------- geometry
BackendResourceId GlesBackend::createGeometry(const GeometryDesc& d, const GeometryBlock& b) {
    auto fail = [&]() { ++stats_.createsFailed; return BackendResourceId(); };
    if (!current_) return fail();
    const uint32_t stride = geometryVertexBytes(d.layout);
    if (stride == 0 || d.vertexCount == 0 || d.vertexCount > kGeometryMaxVertices) return fail();
    if (!b.data || b.vertexCount != d.vertexCount || b.layout != d.layout) return fail();
    const uint64_t bytes = uint64_t(d.vertexCount) * stride;
    clearPendingErrors();
    GLint prevBuf = 0;
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevBuf);
    GLuint name = 0;
    glGenBuffers(1, &name);
    const bool genClean = glClean();
    if (!name || !genClean) { if (name) { glDeleteBuffers(1, &name); glClean(); } return fail(); }
    glBindBuffer(GL_ARRAY_BUFFER, name);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(bytes), b.data, GL_STATIC_DRAW);
    const bool ok = glClean();
    glBindBuffer(GL_ARRAY_BUFFER, GLuint(prevBuf));
    if (!ok) { glDeleteBuffers(1, &name); glClean(); return fail(); }
    GeoRec r; r.name = name; r.vertices = d.vertexCount; r.layout = d.layout;
    const BackendResourceId id = newId();
    geometries_[BackendIdAccess::raw(id)] = r;
    ++stats_.geometriesCreated; stats_.geometriesLive = uint32_t(geometries_.size());
    return id;
}

void GlesBackend::destroyGeometry(BackendResourceId id) {
    auto it = geometries_.find(BackendIdAccess::raw(id));
    if (it == geometries_.end()) { ++stats_.unknownDestroys; return; }
    if (current_) { const GLuint n = it->second.name; glDeleteBuffers(1, &n); }
    geometries_.erase(it);
    stats_.geometriesLive = uint32_t(geometries_.size());
}

// ---------------------------------------------------------------- frame
void GlesBackend::beginFrame(uint32_t w, uint32_t h) {
    ++stats_.framesBegun;
    frameOpen_ = true; passOpen_ = false; frameW_ = w; frameH_ = h;
    if (current_ && w > 0 && h > 0) glViewport(0, 0, GLsizei(w), GLsizei(h));
}

// ---------------------------------------------------------------- UI (9.2)
namespace {
GLuint compileShader(GLenum type, const char* src, std::string& log) {
    GLuint s = glCreateShader(type);
    if (!s) { log += "glCreateShader failed\n"; return 0; }
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char buf[512] = {0}; glGetShaderInfoLog(s, 512, nullptr, buf); log += buf; log += "\n"; glDeleteShader(s); return 0; }
    return s;
}
}  // namespace

bool GlesBackend::buildUi() {
    buildLog_.clear();
    clearPendingErrors();
    GLuint vs = compileShader(GL_VERTEX_SHADER, kUiVertexShader, buildLog_);
    GLuint fs = vs ? compileShader(GL_FRAGMENT_SHADER, kUiFragmentShader, buildLog_) : 0;
    GLuint prog = 0;
    if (vs && fs) {
        prog = glCreateProgram();
        glAttachShader(prog, vs); glAttachShader(prog, fs);
        glLinkProgram(prog);
        GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) { char buf[512] = {0}; glGetProgramInfoLog(prog, 512, nullptr, buf); buildLog_ += buf; buildLog_ += "\n"; glDeleteProgram(prog); prog = 0; }
    }
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    if (prog) {
        aPos_ = glGetAttribLocation(prog, "aPos");           aUV_ = glGetAttribLocation(prog, "aUV");
        aLocalPos_ = glGetAttribLocation(prog, "aLocalPos"); aHalfSize_ = glGetAttribLocation(prog, "aHalfSize");
        aColor_ = glGetAttribLocation(prog, "aColor");       aMode_ = glGetAttribLocation(prog, "aMode");   aRadius_ = glGetAttribLocation(prog, "aRadius");
        uScreen_ = glGetUniformLocation(prog, "uScreen");    uTex_ = glGetUniformLocation(prog, "uTex");
        if (aPos_ < 0 || aUV_ < 0 || aLocalPos_ < 0 || aHalfSize_ < 0 || aColor_ < 0 || aMode_ < 0 || aRadius_ < 0 || uScreen_ < 0 || uTex_ < 0) {
            buildLog_ += "missing attribute or uniform\n"; glDeleteProgram(prog); prog = 0;
        }
    }
    GLuint vbo = 0, white = 0;
    if (prog) {
        GLint prevBuf = 0, prevTex = 0, prevAlign = 4;
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &prevBuf); glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex); glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
        glGenBuffers(1, &vbo);
        glGenTextures(1, &white);
        if (white) {
            const unsigned char px[4] = {255, 255, 255, 255};
            glBindTexture(GL_TEXTURE_2D, white);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
        glBindTexture(GL_TEXTURE_2D, GLuint(prevTex));
        glBindBuffer(GL_ARRAY_BUFFER, GLuint(prevBuf));
        if (!vbo || !white || !glClean()) {
            buildLog_ += "vertex buffer or white texture failed\n";
            if (vbo) glDeleteBuffers(1, &vbo);
            if (white) glDeleteTextures(1, &white);
            glDeleteProgram(prog); glClean(); prog = 0; vbo = 0; white = 0;
        }
    }
    if (!prog) { ++stats_.uiProgramFailures; glClean(); uiProgram_ = 0; uiVbo_ = 0; whiteTex_ = 0; return false; }
    uiProgram_ = prog; uiVbo_ = vbo; whiteTex_ = white;
    return true;
}

void GlesBackend::releaseUi() {
    if (uiProgram_) glDeleteProgram(uiProgram_);
    if (uiVbo_) { const GLuint v = uiVbo_; glDeleteBuffers(1, &v); }
    if (whiteTex_) { const GLuint t = whiteTex_; glDeleteTextures(1, &t); }
    uiProgram_ = 0; uiVbo_ = 0; whiteTex_ = 0; uiReady_ = false;
}

void GlesBackend::applyBlend(UiBlend b) {
    if (b == UiBlend::Opaque) { glDisable(GL_BLEND); return; }
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, b == UiBlend::Additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
}

void GlesBackend::applyClip(bool enabled, const ClipRect& c) {
    if (!enabled) { glDisable(GL_SCISSOR_TEST); return; }
    // UI rects are top-left pixels; GL scissors are bottom-left. Clamp to the frame (negative or oversized values crash some drivers);
    // an empty result is a zero-size scissor, which clips everything (the legacy ScrollView skipped its subtree for the same visible result).
    long x = c.x, w = c.w, h = c.h, y = long(frameH_) - (long(c.y) + h);
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > long(frameW_)) w = long(frameW_) - x;
    if (y + h > long(frameH_)) h = long(frameH_) - y;
    if (w < 0) w = 0;
    if (h < 0) h = 0;
    glEnable(GL_SCISSOR_TEST);
    glScissor(GLint(x), GLint(y), GLsizei(w), GLsizei(h));
}

void GlesBackend::beginPass(PassKind k) {
    if (!frameOpen_ || passOpen_) { ++stats_.passMisuse; return; }
    passOpen_ = true; pass_ = k;
    if (k == PassKind::Ui && current_ && uiReady_) {
        clearPendingErrors();
        glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_STENCIL_TEST); glDisable(GL_SCISSOR_TEST);
        applyBlend(UiBlend::Alpha);
    }
}

void GlesBackend::endPass(PassKind k) {
    if (!frameOpen_ || !passOpen_ || pass_ != k) { ++stats_.passMisuse; return; }
    passOpen_ = false;
    if (k == PassKind::Ui && current_ && uiReady_) {              // a defined end state for whoever draws next
        const int attrs[7] = {aPos_, aUV_, aLocalPos_, aHalfSize_, aColor_, aMode_, aRadius_};
        for (int a : attrs) glDisableVertexAttribArray(GLuint(a));
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glUseProgram(0);
        glDisable(GL_SCISSOR_TEST);
        applyBlend(UiBlend::Alpha);
        if (!glClean()) ++stats_.uiGlErrors;
    }
}

void GlesBackend::drawBatch(PassKind, const BackendDrawItem*, uint32_t count) {
    if (!frameOpen_ || !passOpen_) { ++stats_.passMisuse; return; }
    stats_.drawRequestsNotDrawn += count;           // accepted, not rendered (the extension does not use this path)
}

void GlesBackend::drawUi(const UiSegment& s) {
    if (!frameOpen_ || !passOpen_ || pass_ != PassKind::Ui) { ++stats_.passMisuse; return; }
    if (!uiSegmentWellFormed(s)) { ++stats_.uiSegmentsMalformed; return; }
    ++stats_.uiSegmentsSeen;
    if (s.vertexCount == 0 && s.commandCount == 0) return;       // nothing to draw
    if (!current_ || !uiReady_) { ++stats_.uiSegmentsNoProgram; ++stats_.drawRequestsNotDrawn; return; }
    const UiSegmentPayload* pl = static_cast<const UiSegmentPayload*>(s.data);
    bool anyDraw = false;
    for (uint32_t i = 0; i < s.commandCount && !anyDraw; ++i) anyDraw = pl->commands[i].kind == UiCmdKind::Draw && pl->commands[i].vertCount > 0;
    if (!anyDraw) return;                                        // state-only segment: nothing observable, nothing carried over (every segment states its entry state)

    glBindBuffer(GL_ARRAY_BUFFER, uiVbo_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(uint64_t(s.vertexCount) * sizeof(UiVertex)), pl->vertices, GL_STREAM_DRAW);   // exact size: orphaning, as the legacy flush
    stats_.uiBytesUploaded += uint64_t(s.vertexCount) * sizeof(UiVertex);
    glUseProgram(uiProgram_);
    glUniform2f(uScreen_, float(frameW_), float(frameH_));
    glUniform1i(uTex_, 0);
    const GLsizei stride = GLsizei(sizeof(UiVertex));
    #define GFX_UI_ATTR(loc, n, field) glEnableVertexAttribArray(GLuint(loc)); glVertexAttribPointer(GLuint(loc), n, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(UiVertex, field)))
    GFX_UI_ATTR(aPos_, 2, x); GFX_UI_ATTR(aUV_, 2, u); GFX_UI_ATTR(aLocalPos_, 2, lx); GFX_UI_ATTR(aHalfSize_, 2, hw);
    GFX_UI_ATTR(aColor_, 4, r); GFX_UI_ATTR(aMode_, 1, mode); GFX_UI_ATTR(aRadius_, 1, radius);
    #undef GFX_UI_ATTR
    glActiveTexture(GL_TEXTURE0);
    applyBlend(s.entryState.blend);
    applyClip(s.entryState.clipEnabled, s.entryState.clip);

    GLuint boundTex = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < s.commandCount; ++i) {
        const UiCommand& c = pl->commands[i];
        switch (c.kind) {
        case UiCmdKind::SetClip:   applyClip(true, c.clip); break;
        case UiCmdKind::ClearClip: applyClip(false, ClipRect()); break;
        case UiCmdKind::SetBlend:  applyBlend(c.blend); break;
        case UiCmdKind::Draw: {
            if (c.vertCount == 0) break;
            GLuint tex = whiteTex_;
            if (c.texture.isValid()) {
                auto it = textures_.find(BackendIdAccess::raw(c.texture));
                if (it == textures_.end()) { ++stats_.uiDrawsSkippedTexture; break; }
                tex = it->second.name;
            }
            if (tex != boundTex) { glBindTexture(GL_TEXTURE_2D, tex); boundTex = tex; }
            glDrawArrays(GL_TRIANGLES, GLint(c.vertStart), GLsizei(c.vertCount));
            ++stats_.uiDrawCalls; stats_.uiVerticesDrawn += c.vertCount;
            break;
        }
        }
    }
    ++stats_.uiSegmentsDrawn;
    if (!glClean()) ++stats_.uiGlErrors;
}

void GlesBackend::endFrame() {
    if (passOpen_) ++stats_.passMisuse;
    passOpen_ = false;
}

// ---------------------------------------------------------------- 9.3b: scene and shadow passes
namespace {
// out = a * b, column-major 4x4 (the contract's matrix layout)
void mul4(const float* a, const float* b, float* out) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float v = 0.f;
            for (int k = 0; k < 4; ++k) v += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = v;
        }
}
const float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
constexpr float kDefaultAlphaCut = 0.01f;      // legacy DrawCalls.cpp: uAlphaCut when the material gives none
constexpr unsigned kNearUnit = 1, kFarUnit = 2, kMidUnit = 3;   // legacy texture units of uShadowMap, uShadowMap2, uShadowMap3

// 9.3c: a skinned draw's palette must lie inside the plan's palette, be whole bones (3 vec4 rows) and fit the bone array
bool paletteFits(const FramePlan& p, const DrawCmd& d) {
    return d.paletteOffset >= 0 && d.paletteVecs > 0 && d.paletteVecs % 3 == 0 && d.paletteVecs <= kMaxBoneVecs && p.palette != nullptr &&
           uint64_t(d.paletteOffset) + d.paletteVecs <= p.paletteVecs;
}

inline bool isMeshLayout(GeometryLayout l) { return l == GeometryLayout::PosNormalUv8 || l == GeometryLayout::PosNormalUv8Skin8; }   // the layouts the Lit, Shadow and Sky loops can draw
inline bool finiteColor(const float* c) {   // bit test: NaN comparisons are not reliable under -ffast-math (same reason as extension/graphics/FiniteBits.h)
    for (int i = 0; i < 4; ++i) { uint32_t b; std::memcpy(&b, c + i, sizeof b); if ((b & 0x7F800000u) == 0x7F800000u) return false; }
    return true;
}
struct ProgSrc { const char* vs; const char* fs; const char* name; };
const ProgSrc kProgSrc[7] = {
    {kSceneVertexShader, kSceneFragmentShader, "scene"},
    {kSceneStaticVertexShader, kSceneStaticFragmentShader, "scene_static"},
    {kSceneFoliageVertexShader, kSceneFoliageFragmentShader, "scene_foliage"},
    {kShadowVertexShader, kShadowFragmentShader, "shadow"},
    {kSkyVertexShader, kSkyFragmentShader, "sky"},
    {kLineVertexShader, kLineFragmentShader, "line"},   // contract v8: the Unlit pipeline (verbatim legacy text once regenerated, see GlesSceneShaders.h)
    {kDebugWireVertexShader, kDebugWireFragmentShader, "debug_wire"},   // stage 9.6: the Flat pipeline (stand-in until regenerated, see GlesSceneShaders.h)
};
// the sky program (contract v7) has its own inputs: position only plus these uniforms
const char* const kUnlitUniformNames[] = {"uVP", "uTex", "uUseTex"};
const char* const kFlatUniformNames[] = {"uMVP", "uColor"};
const char* const kSkyUniformNames[] = {"uVP", "uTex", "uSunDir", "uSunColor", "uFogColor", "uSkyHaze", "uSunSize", "uSunGlow"};
const char* const kUniformNames[] = {
    "uMVP", "uModel", "uTex", "uTint", "uAlphaCut", "uLightVP", "uLightVP2", "uLightVP3", "uCamPos", "uSunL", "uSunColor", "uAmbient", "uHemiStrength",
    "uGroundTint", "uWrap", "uExposure", "uInvGamma", "uFogColor", "uFogDensity", "uTexLod", "uPBR", "uPt0Pos", "uPt0Color", "uPt0Intensity", "uPt0Radius",
    "uPt1Pos", "uPt1Color", "uPt1Intensity", "uPt1Radius", "uShadowMap", "uShadowMap2", "uShadowMap3", "uShadowBias", "uShadowTexel", "uMidBias", "uMidTexel",
    "uFarBias", "uFarTexel", "uMidShadowOn", "uFarShadowOn", "uShadowCentre", "uShadowRange", "uShadowStrength", "uShadowAmbient", "uShadowPCFRadius",
    "uSkinned", "uInstanced", "uOutline", "uBones", "uAlphaOut"};
}  // namespace

unsigned GlesBackend::linkScene(const char* vsSrc, const char* fsSrc, const char* name) {
    clearPendingErrors();
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc, sceneLog_);
    GLuint fs = vs ? compileShader(GL_FRAGMENT_SHADER, fsSrc, sceneLog_) : 0;
    GLuint prog = 0;
    if (vs && fs) {
        prog = glCreateProgram();
        glAttachShader(prog, vs); glAttachShader(prog, fs);
        glLinkProgram(prog);
        GLint ok = 0; glGetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) { char buf[512] = {0}; glGetProgramInfoLog(prog, 512, nullptr, buf); sceneLog_ += name; sceneLog_ += ": "; sceneLog_ += buf; sceneLog_ += "\n"; glDeleteProgram(prog); prog = 0; }
    } else { sceneLog_ += name; sceneLog_ += ": compile failed\n"; }
    if (vs) glDeleteShader(vs);
    if (fs) glDeleteShader(fs);
    if (!glClean() && prog) { glDeleteProgram(prog); prog = 0; }
    return prog;
}

bool GlesBackend::buildSceneProgram(SceneProg which) {
    Prog& pr = prog_[which];
    pr.tried = true;
    const ProgSrc& src = kProgSrc[which];
    unsigned prog = linkScene(src.vs, src.fs, src.name);
    bool shrunk = false;
    if (!prog && (which == kProgFull || which == kProgShadow)) {
        // legacy rule (RenderGlobals.cpp): a GPU that cannot hold the bone array gets it shrunk to 3 so the program still links; skinning stays off
        static const char kDef[] = "#define GPU_BONE_VECS 216";
        std::string patched(src.vs); const size_t at = patched.find(kDef);
        if (at != std::string::npos) {
            patched.replace(at, sizeof kDef - 1, "#define GPU_BONE_VECS 3");
            prog = linkScene(patched.c_str(), src.fs, src.name);
            if (prog) { shrunk = true; skinAvailable_ = false; }
        }
    }
    if (prog && which == kProgSky) {
        pr.aPos = glGetAttribLocation(prog, "aPos");
        for (const char* n : kSkyUniformNames) { const int l = glGetUniformLocation(prog, n); if (l >= 0) pr.uni[n] = l; }
        if (pr.aPos < 0 || !pr.uni.count("uVP") || !pr.uni.count("uTex")) { sceneLog_ += src.name; sceneLog_ += ": missing attribute or uniform\n"; glDeleteProgram(prog); prog = 0; }
    } else if (prog && which == kProgUnlit) {
        pr.aPos = glGetAttribLocation(prog, "aPos"); pr.aUV = glGetAttribLocation(prog, "aUV"); pr.aColor = glGetAttribLocation(prog, "aColor");
        for (const char* n : kUnlitUniformNames) { const int l = glGetUniformLocation(prog, n); if (l >= 0) pr.uni[n] = l; }
        if (pr.aPos < 0 || pr.aUV < 0 || pr.aColor < 0 || !pr.uni.count("uVP") || !pr.uni.count("uTex") || !pr.uni.count("uUseTex")) { sceneLog_ += src.name; sceneLog_ += ": missing attribute or uniform\n"; glDeleteProgram(prog); prog = 0; }
    } else if (prog && which == kProgFlat) {
        pr.aPos = glGetAttribLocation(prog, "aPos");
        for (const char* n : kFlatUniformNames) { const int l = glGetUniformLocation(prog, n); if (l >= 0) pr.uni[n] = l; }
        if (pr.aPos < 0 || !pr.uni.count("uMVP") || !pr.uni.count("uColor")) { sceneLog_ += src.name; sceneLog_ += ": missing attribute or uniform\n"; glDeleteProgram(prog); prog = 0; }
    } else if (prog) {
        pr.aPos = glGetAttribLocation(prog, "aPos"); pr.aNorm = glGetAttribLocation(prog, "aNorm"); pr.aUV = glGetAttribLocation(prog, "aUV");
        for (const char* n : kUniformNames) { const int l = glGetUniformLocation(prog, n); if (l >= 0) pr.uni[n] = l; }
        auto loc = [&](const char* n) { auto it = pr.uni.find(n); return it == pr.uni.end() ? -1 : it->second; };
        pr.uMVP = loc("uMVP"); pr.uModel = loc("uModel"); pr.uTex = loc("uTex"); pr.uTint = loc("uTint"); pr.uAlphaCut = loc("uAlphaCut");
        if (which == kProgFoliage) { pr.aInstPos = glGetAttribLocation(prog, "aInstPos"); pr.aInstRot = glGetAttribLocation(prog, "aInstRot"); }   // v10: -1 = cannot instance
        if (which == kProgFull || which == kProgShadow) {
            pr.aJoints = glGetAttribLocation(prog, "aJoints"); pr.aWeights = glGetAttribLocation(prog, "aWeights"); pr.uBones = loc("uBones"); pr.uSkinned = loc("uSkinned");
            if (shrunk || pr.aJoints < 0 || pr.aWeights < 0 || pr.uBones < 0 || pr.uSkinned < 0) { pr.aJoints = pr.aWeights = pr.uBones = -1; }   // this program cannot skin
        }
        const bool shadowProg = which == kProgShadow;
        if (pr.aPos < 0 || pr.uMVP < 0 || (!shadowProg && (pr.aNorm < 0 || pr.aUV < 0 || pr.uTex < 0))) {
            sceneLog_ += src.name; sceneLog_ += ": missing attribute or uniform\n"; glDeleteProgram(prog); prog = 0;
        }
    }
    if (!prog) { ++stats_.sceneProgramFailures; pr = Prog(); pr.tried = true; return false; }
    pr.id = prog; ++stats_.sceneProgramsBuilt;
    return true;
}

GlesBackend::Prog* GlesBackend::sceneProgram(SceneProg which) {
    Prog& pr = prog_[which];
    if (!pr.tried) buildSceneProgram(which);
    return pr.id ? &pr : nullptr;
}

void GlesBackend::releaseShadowTarget(ShadowTarget& t) {
    if (t.fbo) { const GLuint f = t.fbo; glDeleteFramebuffers(1, &f); }
    if (t.depthTex) { const GLuint d = t.depthTex; glDeleteTextures(1, &d); }
    if (t.colorTex) { const GLuint c = t.colorTex; glDeleteTextures(1, &c); }
    if (t.fbo) --stats_.shadowTargetsLive;
    t.fbo = t.depthTex = t.colorTex = 0; t.size = 0;
}

void GlesBackend::releaseScene() {
    for (Prog& p : prog_) { if (p.id) glDeleteProgram(p.id); p = Prog(); }
    for (ShadowTarget& t : shadow_) { releaseShadowTarget(t); t.failedSize = 0; }
    if (sceneWhite_) { const GLuint w = sceneWhite_; glDeleteTextures(1, &w); sceneWhite_ = 0; }
    if (streamVbo_) { const GLuint b = streamVbo_; glDeleteBuffers(1, &b); streamVbo_ = 0; }
    streamUp_ = StreamUp::NotTried;
}

// One cascade's target: depth texture + RGBA colour (some drivers need one) on an FBO, exactly as legacy RenderInit.cpp builds it.
bool GlesBackend::ensureShadowTarget(uint32_t cascade, uint32_t wanted) {
    ShadowTarget& t = shadow_[cascade];
    uint32_t size = wanted;
    if (maxTex_ > 0 && size > uint32_t(maxTex_)) size = uint32_t(maxTex_);
    if (size == 0) return false;
    if (t.fbo && t.size == size) return true;
    if (t.failedSize == size) return false;            // this size already failed: do not retry every frame
    if (t.fbo) releaseShadowTarget(t);
    clearPendingErrors();
    GLint prevTex = 0, prevFbo = 0; glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex); glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    GLuint depth = 0, color = 0, fbo = 0;
    glGenTextures(1, &depth);
    if (depth) {
        glBindTexture(GL_TEXTURE_2D, depth);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, GLsizei(size), GLsizei(size), 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glGenTextures(1, &color);
    if (color) {
        glBindTexture(GL_TEXTURE_2D, color);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, GLsizei(size), GLsizei(size), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    glBindTexture(GL_TEXTURE_2D, GLuint(prevTex));
    bool ok = false;
    if (depth && color) {
        glGenFramebuffers(1, &fbo);
        if (fbo) {
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depth, 0);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
            ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            glBindFramebuffer(GL_FRAMEBUFFER, GLuint(prevFbo));
        }
    }
    if (!glClean()) ok = false;
    if (!ok) {
        if (fbo) glDeleteFramebuffers(1, &fbo);
        if (depth) glDeleteTextures(1, &depth);
        if (color) glDeleteTextures(1, &color);
        glClean(); ++stats_.shadowTargetsFailed; t.failedSize = size;
        return false;
    }
    t.fbo = fbo; t.depthTex = depth; t.colorTex = color; t.size = size; t.failedSize = 0;
    ++stats_.shadowTargetsCreated; ++stats_.shadowTargetsLive;
    return true;
}

// Every per-plan uniform of a scene program. Locations a program does not have are simply absent (the static variant has no point lights etc.).
void GlesBackend::uploadEnv(Prog& p, const SceneEnv& e) {
    auto L = [&](const char* n) { auto it = p.uni.find(n); return it == p.uni.end() ? -1 : it->second; };
    auto f1 = [&](const char* n, float v) { const int l = L(n); if (l >= 0) glUniform1f(l, v); };
    auto f3 = [&](const char* n, const float* v) { const int l = L(n); if (l >= 0) glUniform3f(l, v[0], v[1], v[2]); };
    auto m4 = [&](const char* n, const float* v) { const int l = L(n); if (l >= 0) glUniformMatrix4fv(l, 1, GL_FALSE, v); };
    const ShadowEnv& sh = e.shadow;
    // a cascade is sampled when shadows are on, the cascade is active and its target exists (the last rendered map is reused, as legacy does)
    const bool nearOn = sh.enabled && sh.cascade[0].active && shadow_[0].fbo != 0;
    const bool midOn = nearOn && sh.cascade[1].active && shadow_[1].fbo != 0;
    const bool farOn = nearOn && sh.cascade[2].active && shadow_[2].fbo != 0;
    if (p.uTex >= 0) glUniform1i(p.uTex, 0);
    if (p.uTint >= 0) glUniform4f(p.uTint, 0.f, 0.f, 0.f, 0.f);                         // legacy: no tint
    f3("uCamPos", e.cameraPosition); f3("uSunL", e.sunDirection); f3("uSunColor", e.sunColor);
    f3("uAmbient", e.ambientColor); f1("uHemiStrength", e.hemiStrength); f3("uGroundTint", e.groundTint); f1("uWrap", e.wrap);
    f1("uExposure", e.exposure); f1("uInvGamma", e.invGamma); f3("uFogColor", e.fogColor); f1("uFogDensity", e.fogDensity);
    f3("uTexLod", e.texLod); f3("uPBR", e.pbr);
    for (int i = 0; i < 2; ++i) {
        const PointLightEnv& pl = e.point[i]; const char* pos = i ? "uPt1Pos" : "uPt0Pos"; const char* col = i ? "uPt1Color" : "uPt0Color";
        f3(pos, pl.position); f3(col, pl.color); f1(i ? "uPt1Intensity" : "uPt0Intensity", pl.intensity); f1(i ? "uPt1Radius" : "uPt0Radius", pl.radius);
    }
    // shadow cascades: near = uLightVP/uShadowMap, far = uLightVP2/uShadowMap2, mid = uLightVP3/uShadowMap3 (legacy names)
    m4("uLightVP", sh.cascade[0].lightViewProj); m4("uLightVP2", sh.cascade[2].lightViewProj); m4("uLightVP3", sh.cascade[1].lightViewProj);
    { int l = L("uShadowMap"); if (l >= 0) glUniform1i(l, int(kNearUnit)); l = L("uShadowMap2"); if (l >= 0) glUniform1i(l, int(kFarUnit)); l = L("uShadowMap3"); if (l >= 0) glUniform1i(l, int(kMidUnit)); }
    auto texelOf = [&](int c) { return shadow_[c].size ? 1.0f / float(shadow_[c].size) : 0.0f; };   // the real target size is authoritative (it can be clamped)
    f1("uShadowBias", sh.cascade[0].bias); f1("uShadowTexel", texelOf(0));
    f1("uMidBias", sh.cascade[1].bias); f1("uMidTexel", texelOf(1)); f1("uFarBias", sh.cascade[2].bias); f1("uFarTexel", texelOf(2));
    f1("uMidShadowOn", midOn ? 1.f : 0.f); f1("uFarShadowOn", farOn ? 1.f : 0.f);
    f3("uShadowCentre", sh.centre); f1("uShadowRange", sh.range);
    f1("uShadowStrength", nearOn ? sh.strength : 0.f); f1("uShadowAmbient", sh.ambient);
    f1("uShadowPCFRadius", opts_.shadowFilterTaps > 0 ? sh.pcfRadius : 0.f);               // legacy: taps 0 = one bilinear tap whatever the radius
    f1("uSkinned", 0.f); f1("uInstanced", 0.f); p.skinState = false;                              // skinning is switched on per draw; nothing is instanced
    f1("uAlphaOut", 0.f); p.alphaOut = false;                                            // alpha-phase draws write the texture alpha (shader uniform added in 9.3 fix 2)
    { const int l = L("uOutline"); if (l >= 0) glUniform2f(l, 0.f, 0.f); }
    p.lastCut = -1.f;
}

void GlesBackend::runShadowPass(const FramePlan& plan, const PassPlan& pass) {
    const uint32_t n = pass.drawCmdCount;
    if (!plan.hasEnv || !plan.env.shadow.enabled || pass.cascade >= kShadowCascades || !plan.env.shadow.cascade[pass.cascade].active) { stats_.sceneSkippedNoEnv += n; stats_.drawRequestsNotDrawn += n; return; }
    const ShadowCascadeEnv& cas = plan.env.shadow.cascade[pass.cascade];
    if (!shadowSupported_ || !ensureShadowTarget(pass.cascade, cas.mapSize)) { stats_.shadowSkippedUnsupported += n; stats_.drawRequestsNotDrawn += n; return; }
    Prog* pr = sceneProgram(kProgShadow);
    if (!pr) { stats_.sceneSkippedNoProgram += n; stats_.drawRequestsNotDrawn += n; return; }
    ShadowTarget& t = shadow_[pass.cascade];
    // the maps are never bound for sampling while one is being rendered into (feedback loop)
    for (unsigned u = kNearUnit; u <= kMidUnit; ++u) { glActiveTexture(GL_TEXTURE0 + u); glBindTexture(GL_TEXTURE_2D, 0); }
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glViewport(0, 0, GLsizei(t.size), GLsizei(t.size));
    glDepthMask(GL_TRUE);                                    // must precede glClear (legacy ShadowPass.cpp)
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);     // depth-only
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE); glCullFace(GL_FRONT); glFrontFace(GL_CCW);
    glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(1.0f, 1.0f);
    glDisable(GL_BLEND);
    glUseProgram(pr->id);
    { auto it = pr->uni.find("uSkinned"); if (it != pr->uni.end()) glUniform1f(it->second, 0.f); }
    glEnableVertexAttribArray(GLuint(pr->aPos));
    unsigned boundVbo = 0; float mvp[16];
    pr->skinState = false; pr->skinAttrOn = false;
    for (uint32_t i = 0; i < n; ++i) {
        const DrawCmd& d = pass.drawCmds[i];
        { const Disp dsp = classifyDraw(plan, PassKind::Shadow, d); if (dsp != Disp::Execute) { countSkip(dsp); continue; } }
        const bool skinned = (d.material.flags & kMatSkinned) != 0;
        auto g = geometries_.find(BackendIdAccess::raw(d.geometry));
        if (g == geometries_.end() || d.modelIndex >= int32_t(plan.transformCount) || d.firstVertex + uint64_t(d.vertexCount) > g->second.vertices || (skinned && g->second.layout != GeometryLayout::PosNormalUv8Skin8) || !isMeshLayout(g->second.layout)) { ++stats_.sceneSkippedResource; if (skinned) ++stats_.sceneSkinnedSkipped; ++stats_.drawRequestsNotDrawn; continue; }
        if (skinned) {
            if (!skinAvailable_ || pr->uBones < 0) { ++stats_.sceneSkippedSkinUnavailable; ++stats_.sceneSkinnedSkipped; ++stats_.drawRequestsNotDrawn; continue; }
            if (!paletteFits(plan, d)) { ++stats_.sceneSkippedPalette; ++stats_.sceneSkinnedSkipped; ++stats_.drawRequestsNotDrawn; continue; }
        }
        const float* model = d.modelIndex >= 0 ? plan.transforms + size_t(d.modelIndex) * 16 : nullptr;
        if (model) mul4(cas.lightViewProj, model, mvp); else std::memcpy(mvp, cas.lightViewProj, sizeof mvp);
        glUniformMatrix4fv(pr->uMVP, 1, GL_FALSE, mvp);
        const GLsizei stride = GLsizei(geometryVertexBytes(g->second.layout));
        if (skinned != pr->skinState && pr->uSkinned >= 0) { glUniform1f(pr->uSkinned, skinned ? 1.f : 0.f); pr->skinState = skinned; }
        if (skinned) {
            glUniform4fv(pr->uBones, GLsizei(d.paletteVecs), plan.palette + size_t(d.paletteOffset) * 4);
            if (!pr->skinAttrOn) { glEnableVertexAttribArray(GLuint(pr->aJoints)); glEnableVertexAttribArray(GLuint(pr->aWeights)); pr->skinAttrOn = true; }
        } else if (pr->skinAttrOn) { glDisableVertexAttribArray(GLuint(pr->aJoints)); glDisableVertexAttribArray(GLuint(pr->aWeights)); pr->skinAttrOn = false; }
        if (skinned || boundVbo != g->second.name) {
            glBindBuffer(GL_ARRAY_BUFFER, g->second.name); boundVbo = g->second.name;
            glVertexAttribPointer(GLuint(pr->aPos), 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(0));
            if (skinned) {
                glVertexAttribPointer(GLuint(pr->aJoints), 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(32));
                glVertexAttribPointer(GLuint(pr->aWeights), 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(48));
            }
        }
        glDrawArrays(GL_TRIANGLES, GLint(d.firstVertex), GLsizei(d.vertexCount));
        ++stats_.shadowDrawCalls; stats_.shadowVerticesDrawn += d.vertexCount; ++stats_.planDrawsRendered; if (skinned) ++stats_.shadowSkinnedDrawn;
    }
    if (pr->skinAttrOn) { glDisableVertexAttribArray(GLuint(pr->aJoints)); glDisableVertexAttribArray(GLuint(pr->aWeights)); pr->skinAttrOn = false; }
    glDisableVertexAttribArray(GLuint(pr->aPos));
    glBindBuffer(GL_ARRAY_BUFFER, 0); glUseProgram(0);
    glDisable(GL_POLYGON_OFFSET_FILL); glCullFace(GL_BACK);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(mainFbo_));
    glViewport(mainVp_[0], mainVp_[1], mainVp_[2], mainVp_[3]);       // the scene pass that follows draws into the host's viewport, not the shadow map's
    ++stats_.shadowPassesDrawn;
    if (!glClean()) ++stats_.sceneGlErrors;
}

void GlesBackend::ensureSceneWhite() {
    if (!sceneWhite_) {
        glGenTextures(1, &sceneWhite_);
        if (sceneWhite_) {
            GLint prevTex = 0, prevAlign = 4; glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex); glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
            const unsigned char px[4] = {255, 255, 255, 255};
            glBindTexture(GL_TEXTURE_2D, sceneWhite_); glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign); glBindTexture(GL_TEXTURE_2D, GLuint(prevTex));
        }
    }
}

void GlesBackend::runScenePass(const FramePlan& plan, const PassPlan& pass) {
    const uint32_t n = pass.drawCmdCount;
    if (n == 0) return;
    if (!plan.hasEnv) { stats_.sceneSkippedNoEnv += n; stats_.drawRequestsNotDrawn += n; return; }
    const SceneEnv& env = plan.env;
    ensureSceneWhite();
    // shadow maps on their units (unbound when the cascade is off: the shader's On flag is 0 then)
    const ShadowEnv& sh = env.shadow;
    const bool nearOn = sh.enabled && sh.cascade[0].active && shadow_[0].fbo != 0;
    const unsigned units[3] = {kNearUnit, kMidUnit, kFarUnit};
    for (uint32_t c = 0; c < kShadowCascades; ++c) {
        glActiveTexture(GL_TEXTURE0 + units[c]);
        glBindTexture(GL_TEXTURE_2D, (nearOn && sh.cascade[c].active && shadow_[c].fbo) ? shadow_[c].depthTex : 0);
    }
    glActiveTexture(GL_TEXTURE0);
    ++envSerial_;
    if (!sceneDepthCleared_) { glDepthMask(GL_TRUE); glClear(GL_DEPTH_BUFFER_BIT); sceneDepthCleared_ = true; }
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(GL_CCW);
    bool alphaPhase = false;
    glDepthMask(GL_TRUE); glDisable(GL_BLEND);
    Prog* cur = nullptr; unsigned boundVbo = 0, boundTex = ~0u; float mvp[16];
    bool aNormOn = false;
    for (uint32_t i = 0; i < n; ++i) {
        const DrawCmd& d = pass.drawCmds[i];
        { const Disp dsp = classifyDraw(plan, PassKind::Scene, d); if (dsp != Disp::Execute) { countSkip(dsp); continue; } }
        if (d.pipeline != uint8_t(DrawPipeline::Lit) || d.instanceStream >= 0) {   // contract v8 / stage 9.6: Unlit and Flat have their own program, buffers, blend and depth state; the Lit loop's tracked state is reset around them
            if (cur) { glDisableVertexAttribArray(GLuint(cur->aPos)); glDisableVertexAttribArray(GLuint(cur->aNorm)); glDisableVertexAttribArray(GLuint(cur->aUV));
                       if (cur->skinAttrOn) { glDisableVertexAttribArray(GLuint(cur->aJoints)); glDisableVertexAttribArray(GLuint(cur->aWeights)); cur->skinAttrOn = false; }
                       cur = nullptr; }
            boundVbo = 0; boundTex = ~0u; alphaPhase = false;   // drawUnlit and drawFlat leave the opaque defaults behind
            if (d.instanceStream >= 0) drawInstanced(plan, env, d); else if (d.pipeline == uint8_t(DrawPipeline::Unlit)) drawUnlit(plan, env, d); else drawFlat(plan, env, d);
            continue;
        }
        const uint16_t fl = d.material.flags;
        const bool skinned = (fl & kMatSkinned) != 0;
        auto g = geometries_.find(BackendIdAccess::raw(d.geometry));
        if (g == geometries_.end() || d.modelIndex >= int32_t(plan.transformCount) || d.firstVertex + uint64_t(d.vertexCount) > g->second.vertices || (skinned && g->second.layout != GeometryLayout::PosNormalUv8Skin8) || !isMeshLayout(g->second.layout)) { ++stats_.sceneSkippedResource; if (skinned) ++stats_.sceneSkinnedSkipped; ++stats_.drawRequestsNotDrawn; continue; }
        unsigned texName = sceneWhite_;
        if (d.material.texture.isValid()) {
            auto t = textures_.find(BackendIdAccess::raw(d.material.texture));
            if (t == textures_.end()) { ++stats_.sceneSkippedResource; ++stats_.drawRequestsNotDrawn; continue; }   // never drawn with another texture
            texName = t->second.name;
        }
        // variant (D-4): baked world-space opaque -> static, baked alpha-tested -> foliage, everything else -> full
        const bool alphaWanted = (fl & kMatAlphaTest) != 0 || d.alphaCut > 0.f;
        SceneProg want = kProgFull;
        const bool wantAlpha = (fl & kMatPhaseAlpha) != 0;
        if (opts_.shaderVariants != 0 && d.modelIndex < 0 && !skinned && !wantAlpha) want = alphaWanted ? kProgFoliage : kProgStatic;   // skinning and alpha output exist only in the full program
        Prog* pr = sceneProgram(want);
        if (!pr && want != kProgFull) { ++stats_.variantFallbacks; pr = sceneProgram(kProgFull); }
        if (!pr) { ++stats_.sceneSkippedNoProgram; if (skinned) ++stats_.sceneSkinnedSkipped; ++stats_.drawRequestsNotDrawn; continue; }
        if (skinned) {
            if (!skinAvailable_ || pr->uBones < 0) { ++stats_.sceneSkippedSkinUnavailable; ++stats_.sceneSkinnedSkipped; ++stats_.drawRequestsNotDrawn; continue; }
            if (!paletteFits(plan, d)) { ++stats_.sceneSkippedPalette; ++stats_.sceneSkinnedSkipped; ++stats_.drawRequestsNotDrawn; continue; }
        }
        if (pr != cur) {
            if (cur) { glDisableVertexAttribArray(GLuint(cur->aPos)); glDisableVertexAttribArray(GLuint(cur->aNorm)); glDisableVertexAttribArray(GLuint(cur->aUV));
                       if (cur->skinAttrOn) { glDisableVertexAttribArray(GLuint(cur->aJoints)); glDisableVertexAttribArray(GLuint(cur->aWeights)); cur->skinAttrOn = false; } }
            glUseProgram(pr->id); cur = pr; boundVbo = 0;
            glEnableVertexAttribArray(GLuint(pr->aPos)); glEnableVertexAttribArray(GLuint(pr->aNorm)); glEnableVertexAttribArray(GLuint(pr->aUV)); aNormOn = true;
            if (pr->envSerial != envSerial_) { uploadEnv(*pr, env); pr->envSerial = envSerial_; }
        }
        (void)aNormOn;
        if (wantAlpha != alphaPhase) {
            alphaPhase = wantAlpha;
            // colour blends by the texture alpha; the destination alpha is left alone (a window with an alpha channel must not turn translucent)
            if (alphaPhase) { glEnable(GL_BLEND); glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE); glDepthMask(GL_FALSE); }
            else { glDisable(GL_BLEND); glDepthMask(GL_TRUE); }
        }
        if (pr->alphaOut != wantAlpha) { const auto it = pr->uni.find("uAlphaOut"); if (it != pr->uni.end()) glUniform1f(it->second, wantAlpha ? 1.f : 0.f); pr->alphaOut = wantAlpha; }
        const float* model = d.modelIndex >= 0 ? plan.transforms + size_t(d.modelIndex) * 16 : nullptr;
        if (model) mul4(env.viewProj, model, mvp); else std::memcpy(mvp, env.viewProj, sizeof mvp);
        glUniformMatrix4fv(pr->uMVP, 1, GL_FALSE, mvp);
        if (pr->uModel >= 0) glUniformMatrix4fv(pr->uModel, 1, GL_FALSE, model ? model : kIdentity);
        if (pr->uAlphaCut >= 0) { const float cut = d.alphaCut > 0.f ? d.alphaCut : kDefaultAlphaCut; if (cut != pr->lastCut) { glUniform1f(pr->uAlphaCut, cut); pr->lastCut = cut; } }
        if (texName != boundTex) { glBindTexture(GL_TEXTURE_2D, texName); boundTex = texName; }
        const GLsizei stride = GLsizei(geometryVertexBytes(g->second.layout));
        if (skinned != pr->skinState && pr->uSkinned >= 0) { glUniform1f(pr->uSkinned, skinned ? 1.f : 0.f); pr->skinState = skinned; }
        if (skinned) {
            glUniform4fv(pr->uBones, GLsizei(d.paletteVecs), plan.palette + size_t(d.paletteOffset) * 4);
            if (!pr->skinAttrOn) { glEnableVertexAttribArray(GLuint(pr->aJoints)); glEnableVertexAttribArray(GLuint(pr->aWeights)); pr->skinAttrOn = true; }
        } else if (pr->skinAttrOn) { glDisableVertexAttribArray(GLuint(pr->aJoints)); glDisableVertexAttribArray(GLuint(pr->aWeights)); pr->skinAttrOn = false; }
        if (skinned || boundVbo != g->second.name) {
            glBindBuffer(GL_ARRAY_BUFFER, g->second.name); boundVbo = g->second.name;
            glVertexAttribPointer(GLuint(pr->aPos), 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(0));
            glVertexAttribPointer(GLuint(pr->aNorm), 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(12));
            glVertexAttribPointer(GLuint(pr->aUV), 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(24));
            if (skinned) {
                glVertexAttribPointer(GLuint(pr->aJoints), 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(32));
                glVertexAttribPointer(GLuint(pr->aWeights), 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(48));
            }
        }
        glDrawArrays(GL_TRIANGLES, GLint(d.firstVertex), GLsizei(d.vertexCount));
        ++stats_.sceneDrawCalls; stats_.sceneVerticesDrawn += d.vertexCount; ++stats_.planDrawsRendered; if (skinned) ++stats_.sceneSkinnedDrawn;
    }
    if (cur) { glDisableVertexAttribArray(GLuint(cur->aPos)); glDisableVertexAttribArray(GLuint(cur->aNorm)); glDisableVertexAttribArray(GLuint(cur->aUV));
               if (cur->skinAttrOn) { glDisableVertexAttribArray(GLuint(cur->aJoints)); glDisableVertexAttribArray(GLuint(cur->aWeights)); cur->skinAttrOn = false; } }
    glUseProgram(0); glBindBuffer(GL_ARRAY_BUFFER, 0); glBindTexture(GL_TEXTURE_2D, 0);
    for (unsigned u = kNearUnit; u <= kMidUnit; ++u) { glActiveTexture(GL_TEXTURE0 + u); glBindTexture(GL_TEXTURE_2D, 0); }
    glActiveTexture(GL_TEXTURE0);
    glDepthMask(GL_TRUE); glDisable(GL_BLEND);                                     // defined end state: opaque defaults
    ++stats_.scenePassesDrawn;
    if (!glClean()) ++stats_.sceneGlErrors;
}

// Contract v7: a Sky pass. Ordinary DrawCmds (the host's dome geometry + equirect texture) drawn with the sky program: depth-tested against what
// the Scene pass left (LEQUAL, no depth write, no culling) so only still-empty pixels are shaded. All parameters come from the plan (SceneEnv),
// nothing from the engine. Same end state as a Scene pass (depth write on, blend off, culling on).
void GlesBackend::runSkyPass(const FramePlan& plan, const PassPlan& pass) {
    const uint32_t n = pass.drawCmdCount;
    if (n == 0) return;
    if (!plan.hasEnv) { stats_.skySkippedNoEnv += n; stats_.drawRequestsNotDrawn += n; return; }
    Prog* pr = sceneProgram(kProgSky);
    if (!pr) { stats_.skySkippedNoProgram += n; stats_.drawRequestsNotDrawn += n; return; }
    const SceneEnv& env = plan.env;
    ensureSceneWhite();
    if (!sceneDepthCleared_) { glDepthMask(GL_TRUE); glClear(GL_DEPTH_BUFFER_BIT); sceneDepthCleared_ = true; }
    glDepthMask(GL_FALSE); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDisable(GL_CULL_FACE); glDisable(GL_BLEND);
    glUseProgram(pr->id);
    auto loc = [&](const char* nm) { const auto it = pr->uni.find(nm); return it == pr->uni.end() ? -1 : it->second; };
    glUniformMatrix4fv(loc("uVP"), 1, GL_FALSE, env.sky.viewProj);
    glUniform1i(loc("uTex"), 0);
    if (loc("uSunDir") >= 0) glUniform3f(loc("uSunDir"), env.sunDirection[0], env.sunDirection[1], env.sunDirection[2]);
    if (loc("uSunColor") >= 0) glUniform3f(loc("uSunColor"), env.sunColor[0], env.sunColor[1], env.sunColor[2]);
    if (loc("uFogColor") >= 0) glUniform3f(loc("uFogColor"), env.fogColor[0], env.fogColor[1], env.fogColor[2]);
    if (loc("uSkyHaze") >= 0) glUniform1f(loc("uSkyHaze"), env.sky.haze);
    if (loc("uSunSize") >= 0) glUniform1f(loc("uSunSize"), env.sky.sunSize);
    if (loc("uSunGlow") >= 0) glUniform1f(loc("uSunGlow"), env.sky.sunGlow);
    glActiveTexture(GL_TEXTURE0);
    glEnableVertexAttribArray(GLuint(pr->aPos));
    unsigned boundVbo = 0, boundTex = ~0u;
    for (uint32_t i = 0; i < n; ++i) {
        const DrawCmd& d = pass.drawCmds[i];
        { const Disp dsp = classifyDraw(plan, PassKind::Sky, d); if (dsp != Disp::Execute) { countSkip(dsp); continue; } }
        auto g = geometries_.find(BackendIdAccess::raw(d.geometry));
        if (g == geometries_.end() || d.firstVertex + uint64_t(d.vertexCount) > g->second.vertices || !isMeshLayout(g->second.layout)) { ++stats_.skySkippedResource; ++stats_.drawRequestsNotDrawn; continue; }
        unsigned texName = sceneWhite_;
        if (d.material.texture.isValid()) {
            auto t = textures_.find(BackendIdAccess::raw(d.material.texture));
            if (t == textures_.end()) { ++stats_.skySkippedResource; ++stats_.drawRequestsNotDrawn; continue; }   // never drawn with another texture
            texName = t->second.name;
        }
        if (texName != boundTex) { glBindTexture(GL_TEXTURE_2D, texName); boundTex = texName; }
        if (boundVbo != g->second.name) {
            glBindBuffer(GL_ARRAY_BUFFER, g->second.name); boundVbo = g->second.name;
            glVertexAttribPointer(GLuint(pr->aPos), 3, GL_FLOAT, GL_FALSE, GLsizei(geometryVertexBytes(g->second.layout)), reinterpret_cast<const void*>(0));
        }
        glDrawArrays(GL_TRIANGLES, GLint(d.firstVertex), GLsizei(d.vertexCount));
        ++stats_.skyDrawCalls; stats_.skyVerticesDrawn += d.vertexCount; ++stats_.planDrawsRendered;
    }
    glDisableVertexAttribArray(GLuint(pr->aPos));
    glUseProgram(0); glBindBuffer(GL_ARRAY_BUFFER, 0); glBindTexture(GL_TEXTURE_2D, 0);
    glDepthMask(GL_TRUE); glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(GL_CCW);   // defined end state, same as a Scene pass
    ++stats_.skyPassesDrawn;
    if (!glClean()) ++stats_.sceneGlErrors;
}

// v9: legacy PostFX anyEffect(): any effect on, or a scene scale below 0.98
static bool postAnyEffect(const PostEnv& e) {
    return e.bloom || e.vignette > 0.001f || e.chromatic > 0.00001f || e.grain > 0.0005f || e.sharpen > 0.001f || e.sceneScale < 0.98f;
}

void GlesBackend::execute(const FramePlan& p) {
    ++stats_.plansExecuted;
    auto known = [&](BackendResourceId id) { return geometries_.count(BackendIdAccess::raw(id)) != 0; };
    auto knownTex = [&](BackendResourceId id) { return !id.isValid() || textures_.count(BackendIdAccess::raw(id)) != 0; };
    for (uint32_t i = 0; i < p.resourceCount; ++i) {
        const uint64_t r = BackendIdAccess::raw(p.resources[i]);
        if (!geometries_.count(r) && !textures_.count(r)) ++stats_.planUnknownRefs;
    }
    uint32_t draws = 0;
    for (uint32_t pi = 0; pi < p.passCount; ++pi)
        for (uint32_t di = 0; di < p.passes[pi].drawCmdCount; ++di) {
            const DrawCmd& d = p.passes[pi].drawCmds[di];
            ++stats_.planDraws; ++draws;
            if ((d.streamIndex < 0 && !known(d.geometry)) || !knownTex(d.material.texture)) ++stats_.planUnknownRefs;   // v8: a stream draw has no geometry handle by design
        }
    if (draws == 0) return;
    if (!current_) { stats_.planDrawsNoContext += draws; stats_.drawRequestsNotDrawn += draws; return; }
    // the host's framebuffer and viewport come back when the plan is done (shadow passes render elsewhere)
    clearPendingErrors();
    GLint prevFbo = 0, vp[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo); glGetIntegerv(GL_VIEWPORT, vp);
    streamUp_ = StreamUp::NotTried;   // v8: the stream block is uploaded once per execute(), at the first surviving stream draw
    mainFbo_ = prevFbo; sceneDepthCleared_ = false; for (int i = 0; i < 4; ++i) mainVp_[i] = vp[i];
    // v9: a Post pass (the last pass) with a PostEnv that has an effect on makes the Scene and Sky passes render into the backend's scene target; the Post pass
    // composites it to the host framebuffer. No Post pass, no PostEnv, no effect, or a latched failure: exactly v8 behaviour.
    bool hasPostPass = false;
    for (uint32_t pi = 0; pi < p.passCount; ++pi) if (p.passes[pi].kind == PassKind::Post) hasPostPass = true;
    postActive_ = false;
    if (hasPostPass) {
        if (!p.hasPost || postDead_ || !postAnyEffect(p.post) || vp[2] < 16 || vp[3] < 16) ++stats_.postPassesIgnored;
        else if (postBegin(p.post, vp)) { postActive_ = true; mainFbo_ = int(post_.sceneFbo); mainVp_[0] = 0; mainVp_[1] = 0; mainVp_[2] = post_.w; mainVp_[3] = post_.h; }
        else { glBindFramebuffer(GL_FRAMEBUFFER, GLuint(prevFbo)); glViewport(vp[0], vp[1], vp[2], vp[3]); }   // latched: the frame draws straight to the host
    }
    for (uint32_t pi = 0; pi < p.passCount; ++pi) {
        if (p.passes[pi].kind == PassKind::Shadow) runShadowPass(p, p.passes[pi]);
        else if (p.passes[pi].kind == PassKind::Sky) runSkyPass(p, p.passes[pi]);
        else if (p.passes[pi].kind == PassKind::Post) { if (postActive_) { postEnd(p.post, vp, prevFbo); postActive_ = false; mainFbo_ = prevFbo; for (int i = 0; i < 4; ++i) mainVp_[i] = vp[i]; } }
        else runScenePass(p, p.passes[pi]);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(prevFbo));
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    if (!glClean()) ++stats_.sceneGlErrors;
}

// ---------------------------------------------------------------- contract v8 (stage 9.5)
// One function, one disposition per draw, evaluated before any GL call or tracked-state change. Categories 2 and 3 of GraphicsContract_v8_Review.md 4b;
// the resource, texture, program, skin and upload categories (4-8) stay at their sites. The predicates overlap; the order makes the outcome exclusive.
GlesBackend::Disp GlesBackend::classifyDraw(const FramePlan& plan, PassKind kind, const DrawCmd& d) const {
    const bool isStream = d.streamIndex >= 0;
    // category 2, structural: enums, colour, the pass-kind and pipeline rules, stream table, vertex-count rule
    if (d.pipeline > uint8_t(DrawPipeline::Flat) || d.topology > uint8_t(DrawTopology::Lines) || d.blend > uint8_t(DrawBlend::Additive) || (d.depth & ~kDepthBitsAll) != 0) return Disp::Invalid;
    const DrawPipeline pipe = DrawPipeline(d.pipeline);
    if (!finiteColor(d.color) || (pipe != DrawPipeline::Flat && !drawColorIsDefault(d.color))) return Disp::Invalid;
    const bool defState = d.topology == uint8_t(DrawTopology::Triangles) && d.blend == uint8_t(DrawBlend::Opaque) && d.depth == kDepthDefault;
    const bool plain = d.material.flags == 0 && d.modelIndex == -1 && d.paletteOffset == -1 && d.paletteVecs == 0;
    bool combo;
    if (kind != PassKind::Scene) combo = pipe == DrawPipeline::Lit && !isStream && defState;
    else if (pipe == DrawPipeline::Lit) combo = defState;
    else if (pipe == DrawPipeline::Unlit) combo = d.topology == uint8_t(DrawTopology::Triangles) && (d.blend == uint8_t(DrawBlend::Alpha) || d.blend == uint8_t(DrawBlend::Additive)) && plain;
    else combo = d.topology == uint8_t(DrawTopology::Lines) && d.blend == uint8_t(DrawBlend::Opaque) && plain && !d.material.texture.isValid();
    if (!combo) return Disp::Invalid;
    if (d.streamIndex < -1 || (isStream && (uint32_t(d.streamIndex) >= plan.streamCount || !plan.streams || d.geometry.isValid()))) return Disp::Invalid;
    if (!drawVertexCountValid(DrawTopology(d.topology), d.vertexCount)) return Disp::Invalid;
    if (isStream) {
        const StreamPlan& sp = plan.streams[d.streamIndex];
        const uint32_t stride = geometryVertexBytes(sp.layout);
        if (stride == 0 || uint64_t(sp.offset) + sp.bytes > plan.streamBytes || (sp.bytes && !plan.streamData) || uint64_t(d.firstVertex) + d.vertexCount > sp.bytes / stride) return Disp::Invalid;
        const bool layoutOk = pipe == DrawPipeline::Unlit ? sp.layout == GeometryLayout::PosUvColor9 : pipe == DrawPipeline::Flat ? sp.layout == GeometryLayout::Pos3 : isMeshLayout(sp.layout);
        if (!layoutOk) return Disp::Invalid;
    }
    // category 3, valid but not implemented by this backend, in this exact precedence (Flat executes since stage 9.6)
    if (pipe == DrawPipeline::Lit && isStream) return (d.material.flags & kMatSkinned) ? Disp::SkinnedStreamNotImplemented : Disp::LitStreamNotImplemented;
    return Disp::Execute;
}

void GlesBackend::countSkip(Disp d) {
    switch (d) {
        case Disp::Invalid: ++stats_.drawsSkippedInvalid; break;
        case Disp::SkinnedStreamNotImplemented: ++stats_.drawsSkippedSkinnedStreamNotImplemented; break;
        case Disp::LitStreamNotImplemented: ++stats_.drawsSkippedLitStreamNotImplemented; break;
        case Disp::Execute: return;
    }
    ++stats_.drawRequestsNotDrawn;
}

// The whole stream block, once per execute(), as a buffer replacement (orphaning). A failure marks the block failed for this execute: every surviving
// stream draw is then skipped (`streamDrawsSkippedUpload`); a stream draw is never issued against stale or partial contents.
bool GlesBackend::uploadStreams(const FramePlan& plan) {
    if (streamUp_ != StreamUp::NotTried) return streamUp_ == StreamUp::Ok;
    clearPendingErrors();
    if (!streamVbo_) { GLuint b = 0; glGenBuffers(1, &b); streamVbo_ = b; }
    bool ok = streamVbo_ != 0;
    if (ok) {
        glBindBuffer(GL_ARRAY_BUFFER, streamVbo_);
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(plan.streamBytes), plan.streamData, GL_STREAM_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        ok = glClean();
    }
    streamUp_ = ok ? StreamUp::Ok : StreamUp::Failed;
    if (ok) { ++stats_.streamsUploaded; stats_.streamBytesUploaded += plan.streamBytes; } else ++stats_.streamUploadFailures;
    return ok;
}

// One Unlit draw: alpha or additive triangles with a vertex colour (and an optional texture), two-sided, depth test and write from the draw bits. Every
// GL state it changes is put back to the Scene pass defaults before it returns (depth write and test on, blend off, culling on, no program).
bool GlesBackend::drawUnlit(const FramePlan& plan, const SceneEnv& env, const DrawCmd& d) {
    const bool isStream = d.streamIndex >= 0;
    unsigned vbo = 0; uint32_t base = 0;
    if (!isStream) {
        auto g = geometries_.find(BackendIdAccess::raw(d.geometry));
        if (g == geometries_.end() || d.firstVertex + uint64_t(d.vertexCount) > g->second.vertices || g->second.layout != GeometryLayout::PosUvColor9) { ++stats_.sceneSkippedResource; ++stats_.drawRequestsNotDrawn; return false; }
        vbo = g->second.name;
    }
    unsigned texName = sceneWhite_; const bool useTex = d.material.texture.isValid();
    if (useTex) {
        auto t = textures_.find(BackendIdAccess::raw(d.material.texture));
        if (t == textures_.end()) { ++stats_.sceneSkippedResource; ++stats_.drawRequestsNotDrawn; return false; }   // never drawn with another texture
        texName = t->second.name;
    }
    Prog* pr = sceneProgram(kProgUnlit);
    if (!pr) { ++stats_.sceneSkippedNoProgram; ++stats_.drawRequestsNotDrawn; return false; }
    if (isStream) {
        if (!uploadStreams(plan)) { ++stats_.streamDrawsSkippedUpload; ++stats_.drawRequestsNotDrawn; return false; }
        vbo = streamVbo_; base = plan.streams[d.streamIndex].offset;
    }
    constexpr GLsizei kStride = 36;
    glUseProgram(pr->id);
    glUniformMatrix4fv(pr->uni.at("uVP"), 1, GL_FALSE, env.viewProj);
    glUniform1i(pr->uni.at("uTex"), 0); glUniform1f(pr->uni.at("uUseTex"), useTex ? 1.f : 0.f);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texName);
    glDisable(GL_CULL_FACE); glEnable(GL_BLEND);
    if (d.blend == uint8_t(DrawBlend::Additive)) glBlendFunc(GL_SRC_ALPHA, GL_ONE); else glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    if (d.depth & kDepthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    glDepthMask((d.depth & kDepthWrite) ? GL_TRUE : GL_FALSE);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glEnableVertexAttribArray(GLuint(pr->aPos)); glEnableVertexAttribArray(GLuint(pr->aUV)); glEnableVertexAttribArray(GLuint(pr->aColor));
    glVertexAttribPointer(GLuint(pr->aPos), 3, GL_FLOAT, GL_FALSE, kStride, reinterpret_cast<const void*>(uintptr_t(base) + 0));
    glVertexAttribPointer(GLuint(pr->aUV), 2, GL_FLOAT, GL_FALSE, kStride, reinterpret_cast<const void*>(uintptr_t(base) + 12));
    glVertexAttribPointer(GLuint(pr->aColor), 4, GL_FLOAT, GL_FALSE, kStride, reinterpret_cast<const void*>(uintptr_t(base) + 20));
    glDrawArrays(GL_TRIANGLES, GLint(d.firstVertex), GLsizei(d.vertexCount));
    glDisableVertexAttribArray(GLuint(pr->aPos)); glDisableVertexAttribArray(GLuint(pr->aUV)); glDisableVertexAttribArray(GLuint(pr->aColor));
    glBindBuffer(GL_ARRAY_BUFFER, 0); glBindTexture(GL_TEXTURE_2D, 0); glUseProgram(0);
    glDepthMask(GL_TRUE); glEnable(GL_DEPTH_TEST); glDisable(GL_BLEND); glEnable(GL_CULL_FACE);   // the Scene pass defaults
    ++stats_.sceneDrawCalls; stats_.sceneVerticesDrawn += d.vertexCount; ++stats_.planDrawsRendered; ++stats_.unlitDrawCalls; stats_.unlitVerticesDrawn += d.vertexCount;
    return true;
}

// One INSTANCED Lit draw (stage 9.8, contract v10): retained PosNormalUv8 geometry drawn `instanceCount` times with the foliage program (uInstanced = 1). Each
// instance is one Inst6 record of the plan's stream block (x y z scale | sin cos of the yaw), read through divisor-1 attributes; the vertices are world-space
// (no model matrix), uMVP is the view-projection. ONE stream upload serves every instanced draw of the frame (the legacy code re-specified a buffer per draw).
// Without instancing (no ES 3 / extension, or the program lacks the inputs) the draw is skipped by name and the adapter bakes instead.
bool GlesBackend::drawInstanced(const FramePlan& plan, const SceneEnv& env, const DrawCmd& d) {
    auto g = geometries_.find(BackendIdAccess::raw(d.geometry));
    if (g == geometries_.end() || d.firstVertex + uint64_t(d.vertexCount) > g->second.vertices || g->second.layout != GeometryLayout::PosNormalUv8) { ++stats_.sceneSkippedResource; ++stats_.drawRequestsNotDrawn; return false; }
    unsigned texName = sceneWhite_;
    if (d.material.texture.isValid()) {
        auto t = textures_.find(BackendIdAccess::raw(d.material.texture));
        if (t == textures_.end()) { ++stats_.sceneSkippedResource; ++stats_.drawRequestsNotDrawn; return false; }   // never drawn with another texture
        texName = t->second.name;
    }
    if (!instancing_) { ++stats_.drawsSkippedInstancingUnavailable; ++stats_.drawRequestsNotDrawn; return false; }
    Prog* pr = sceneProgram(kProgFoliage);
    if (!pr) { ++stats_.sceneSkippedNoProgram; ++stats_.drawRequestsNotDrawn; return false; }
    const auto uInst = pr->uni.find("uInstanced");
    if (pr->aInstPos < 0 || pr->aInstRot < 0 || uInst == pr->uni.end()) { ++stats_.drawsSkippedInstancingUnavailable; ++stats_.drawRequestsNotDrawn; return false; }
    if (!uploadStreams(plan)) { ++stats_.streamDrawsSkippedUpload; ++stats_.drawRequestsNotDrawn; return false; }
    const uint32_t instBase = plan.streams[d.instanceStream].offset;
    glUseProgram(pr->id);
    if (pr->envSerial != envSerial_) { uploadEnv(*pr, env); pr->envSerial = envSerial_; }
    glUniform1f(uInst->second, 1.f);
    glUniformMatrix4fv(pr->uMVP, 1, GL_FALSE, env.viewProj);
    if (pr->uModel >= 0) glUniformMatrix4fv(pr->uModel, 1, GL_FALSE, kIdentity);
    if (pr->uAlphaCut >= 0) glUniform1f(pr->uAlphaCut, d.alphaCut > 0.f ? d.alphaCut : kDefaultAlphaCut);
    pr->lastCut = -1.f;
    { const auto it = pr->uni.find("uAlphaOut"); if (it != pr->uni.end()) glUniform1f(it->second, 0.f); pr->alphaOut = false; }
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texName);
    if (d.material.flags & kMatDoubleSided) glDisable(GL_CULL_FACE);
    glBindBuffer(GL_ARRAY_BUFFER, g->second.name);
    glEnableVertexAttribArray(GLuint(pr->aPos)); glEnableVertexAttribArray(GLuint(pr->aNorm)); glEnableVertexAttribArray(GLuint(pr->aUV));
    glVertexAttribPointer(GLuint(pr->aPos), 3, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<const void*>(0));
    glVertexAttribPointer(GLuint(pr->aNorm), 3, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<const void*>(12));
    glVertexAttribPointer(GLuint(pr->aUV), 2, GL_FLOAT, GL_FALSE, 32, reinterpret_cast<const void*>(24));
    glBindBuffer(GL_ARRAY_BUFFER, streamVbo_);
    glEnableVertexAttribArray(GLuint(pr->aInstPos)); glEnableVertexAttribArray(GLuint(pr->aInstRot));
    glVertexAttribPointer(GLuint(pr->aInstPos), 4, GL_FLOAT, GL_FALSE, 24, reinterpret_cast<const void*>(uintptr_t(instBase) + 0));
    glVertexAttribPointer(GLuint(pr->aInstRot), 2, GL_FLOAT, GL_FALSE, 24, reinterpret_cast<const void*>(uintptr_t(instBase) + 16));
    fnDivisor_(GLuint(pr->aInstPos), 1); fnDivisor_(GLuint(pr->aInstRot), 1);
    fnDrawInstanced_(GL_TRIANGLES, GLint(d.firstVertex), GLsizei(d.vertexCount), GLsizei(d.instanceCount));
    fnDivisor_(GLuint(pr->aInstPos), 0); fnDivisor_(GLuint(pr->aInstRot), 0);   // divisors are vertex-array state: never leave them on for the next program
    glDisableVertexAttribArray(GLuint(pr->aInstPos)); glDisableVertexAttribArray(GLuint(pr->aInstRot));
    glDisableVertexAttribArray(GLuint(pr->aPos)); glDisableVertexAttribArray(GLuint(pr->aNorm)); glDisableVertexAttribArray(GLuint(pr->aUV));
    glUniform1f(uInst->second, 0.f);
    glBindBuffer(GL_ARRAY_BUFFER, 0); glBindTexture(GL_TEXTURE_2D, 0); glUseProgram(0);
    glEnable(GL_CULL_FACE);   // the Scene pass default
    ++stats_.sceneDrawCalls; stats_.sceneVerticesDrawn += d.vertexCount; ++stats_.planDrawsRendered;
    ++stats_.instancedDrawCalls; stats_.instancesDrawn += d.instanceCount; stats_.instancedVerticesDrawn += uint64_t(d.vertexCount) * d.instanceCount;
    return true;
}

// One Flat draw (stage 9.6): GL_LINES over Pos3 vertices (12 bytes, position only) in ONE colour (the draw's rgb; the legacy program outputs alpha 1 and the blend is Opaque by contract), world-space points transformed by the environment's view-projection. Depth test and write come from the draw bits (the debug wires use
// none: always on top). Like drawUnlit, every GL state it changes is put back to the Scene pass defaults before it returns.
bool GlesBackend::drawFlat(const FramePlan& plan, const SceneEnv& env, const DrawCmd& d) {
    const bool isStream = d.streamIndex >= 0;
    unsigned vbo = 0; uint32_t base = 0;
    if (!isStream) {
        auto g = geometries_.find(BackendIdAccess::raw(d.geometry));
        if (g == geometries_.end() || d.firstVertex + uint64_t(d.vertexCount) > g->second.vertices || g->second.layout != GeometryLayout::Pos3) { ++stats_.sceneSkippedResource; ++stats_.drawRequestsNotDrawn; return false; }
        vbo = g->second.name;
    }
    Prog* pr = sceneProgram(kProgFlat);
    if (!pr) { ++stats_.sceneSkippedNoProgram; ++stats_.drawRequestsNotDrawn; return false; }
    if (isStream) {
        if (!uploadStreams(plan)) { ++stats_.streamDrawsSkippedUpload; ++stats_.drawRequestsNotDrawn; return false; }
        vbo = streamVbo_; base = plan.streams[d.streamIndex].offset;
    }
    constexpr GLsizei kStride = 12;
    glUseProgram(pr->id);
    glUniformMatrix4fv(pr->uni.at("uMVP"), 1, GL_FALSE, env.viewProj);
    glUniform3f(pr->uni.at("uColor"), d.color[0], d.color[1], d.color[2]);   // legacy debug_wire.frag: uniform vec3 uColor, alpha fixed at 1
    glDisable(GL_BLEND);
    if (d.depth & kDepthTest) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    glDepthMask((d.depth & kDepthWrite) ? GL_TRUE : GL_FALSE);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glEnableVertexAttribArray(GLuint(pr->aPos));
    glVertexAttribPointer(GLuint(pr->aPos), 3, GL_FLOAT, GL_FALSE, kStride, reinterpret_cast<const void*>(uintptr_t(base)));
    glDrawArrays(GL_LINES, GLint(d.firstVertex), GLsizei(d.vertexCount));
    glDisableVertexAttribArray(GLuint(pr->aPos));
    glBindBuffer(GL_ARRAY_BUFFER, 0); glUseProgram(0);
    glDepthMask(GL_TRUE); glEnable(GL_DEPTH_TEST);   // the Scene pass defaults (blend stays off, culling untouched)
    ++stats_.sceneDrawCalls; stats_.sceneVerticesDrawn += d.vertexCount; ++stats_.planDrawsRendered; ++stats_.flatDrawCalls; stats_.flatVerticesDrawn += d.vertexCount;
    return true;
}

// ---------------------------------------------------------------- contract v9 (stage 9.7): post effects
// A port of the legacy PostFX (verbatim shader text, same targets, same pass structure, same fail-once-then-bypass rule). Differences by design: the
// settings arrive in the plan (PostEnv, including the grain clock), the scene target is cleared here (colour with the host's clear colour, and depth), and
// the host framebuffer and viewport it composites to are the ones bound when execute() started.

void GlesBackend::postLatch(const char* why) {
    sceneLog_ += "post: disabled: "; sceneLog_ += why; sceneLog_ += "\n";
    postDead_ = true; postActive_ = false; ++stats_.postDisabled;
    postFreeTargets(true);
}

void GlesBackend::postFreeTargets(bool deleteGl) {
    if (deleteGl) {
        if (post_.sceneFbo) { GLuint n = post_.sceneFbo; glDeleteFramebuffers(1, &n); }
        if (post_.sceneTex) { GLuint n = post_.sceneTex; glDeleteTextures(1, &n); }
        if (post_.sceneDepth) { GLuint n = post_.sceneDepth; glDeleteRenderbuffers(1, &n); }
        for (PostHalf* h : {&post_.a, &post_.b}) {
            if (h->fbo) { GLuint n = h->fbo; glDeleteFramebuffers(1, &n); }
            if (h->tex) { GLuint n = h->tex; glDeleteTextures(1, &n); }
        }
    }
    post_.sceneFbo = post_.sceneTex = post_.sceneDepth = 0; post_.a = PostHalf(); post_.b = PostHalf(); post_.w = post_.h = 0;
}

static unsigned postMakeTex(int w, int h) {
    GLuint t = 0; glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

bool GlesBackend::postBuildTargets(int w, int h) {
    postFreeTargets(true);
    post_.sceneTex = postMakeTex(w, h);
    glGenFramebuffers(1, &post_.sceneFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, post_.sceneFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, post_.sceneTex, 0);
    glGenRenderbuffers(1, &post_.sceneDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, post_.sceneDepth);
    bool ok = false;
    for (GLenum fmt : {GLenum(0x81A6) /* GL_DEPTH_COMPONENT24 */, GLenum(GL_DEPTH_COMPONENT16)}) {   // 24 bit first (matches the default framebuffer), then 16
        glRenderbufferStorage(GL_RENDERBUFFER, fmt, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, post_.sceneDepth);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) { ok = true; break; }
    }
    if (!ok) return false;
    const int qw = w / 4 > 1 ? w / 4 : 1, qh = h / 4 > 1 ? h / 4 : 1;
    for (PostHalf* hf : {&post_.a, &post_.b}) {
        hf->w = qw; hf->h = qh; hf->tex = postMakeTex(qw, qh);
        glGenFramebuffers(1, &hf->fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, hf->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hf->tex, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    }
    glBindTexture(GL_TEXTURE_2D, 0); glBindRenderbuffer(GL_RENDERBUFFER, 0);
    post_.w = w; post_.h = h; ++stats_.postTargetBuilds;
    return true;
}

bool GlesBackend::postBuildShaders() {
    postShadersTried_ = true;
    const char* fs[4] = {kPostBrightShader, kPostBlurShader, kPostCompositeShader, kPostCompositeLeanShader};
    const char* names[4] = {"bright", "blur", "composite", "composite-lean"};
    for (int i = 0; i < 4; ++i) {
        GLuint v = compileShader(GL_VERTEX_SHADER, kPostVertexShader, sceneLog_), f = v ? compileShader(GL_FRAGMENT_SHADER, fs[i], sceneLog_) : 0;
        GLuint p = 0;
        if (v && f) {
            p = glCreateProgram(); glAttachShader(p, v); glAttachShader(p, f);
            glBindAttribLocation(p, 0, "aPos");
            glLinkProgram(p);
            GLint ok = 0; glGetProgramiv(p, GL_LINK_STATUS, &ok);
            if (!ok) { char b[512] = {0}; glGetProgramInfoLog(p, 512, nullptr, b); sceneLog_ += names[i]; sceneLog_ += ": "; sceneLog_ += b; sceneLog_ += "\n"; glDeleteProgram(p); p = 0; }
        }
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        if (!p) { if (i < 3) return false; continue; }   // the lean composite is optional: without it the full composite is always used
        post_.prog[i] = p;
        static const char* const un[] = {"uScene", "uTh", "uKnee", "uTex", "uDir", "uBloom", "uBloomI", "uVig", "uCA", "uGrain", "uSharp", "uTexel", "uTime"};
        for (const char* n : un) { const int l = glGetUniformLocation(p, n); if (l >= 0) post_.uni[i][n] = l; }
    }
    static const float tri[] = {-1.f, -1.f, 3.f, -1.f, -1.f, 3.f};   // one oversized triangle covers the screen
    glGenBuffers(1, &post_.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, post_.vbo); glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STATIC_DRAW); glBindBuffer(GL_ARRAY_BUFFER, 0);
    return post_.vbo != 0;
}

void GlesBackend::postDrawTri() {
    glBindBuffer(GL_ARRAY_BUFFER, post_.vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, nullptr);   // tightly packed vec2 (stride 8 is what stride 0 means for this layout)
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

bool GlesBackend::postBegin(const PostEnv& pe, const int vp[4]) {
    clearPendingErrors();
    if (!postShadersTried_ || !post_.prog[2]) {
        if (!post_.prog[2] && !postBuildShaders()) { postLatch("shader build failed"); return false; }
    }
    const float sc = pe.sceneScale < 0.4f ? 0.4f : pe.sceneScale > 1.f ? 1.f : pe.sceneScale;
    const int sw = int(float(vp[2]) * sc) & ~1, sh = int(float(vp[3]) * sc) & ~1;   // the 3D scene is drawn at this size
    if (sw < 2 || sh < 2) { postLatch("scene target too small"); return false; }
    if (sw != post_.w || sh != post_.h) {
        if (!postBuildTargets(sw, sh)) { postLatch("framebuffer incomplete"); return false; }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, post_.sceneFbo);
    glViewport(0, 0, post_.w, post_.h);
    glDisable(GL_SCISSOR_TEST); glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); glDepthMask(GL_TRUE);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);   // the host's glClearColor; depth is cleared here, so the scene pass skips its own clear
    sceneDepthCleared_ = true;
    if (!glClean()) { postLatch("GL error while preparing the scene target"); return false; }
    return true;
}

void GlesBackend::postEnd(const PostEnv& pe, const int vp[4], int hostFbo) {
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE); glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_FALSE); glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    unsigned bloomTex = 0;
    if (pe.bloom && pe.bloomIntensity > 0.001f) {
        auto& ub = post_.uni[0]; auto& ul = post_.uni[1];
        // 1) bright pass: scene -> A (quarter resolution)
        glBindFramebuffer(GL_FRAMEBUFFER, post_.a.fbo); glViewport(0, 0, post_.a.w, post_.a.h);
        glUseProgram(post_.prog[0]);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, post_.sceneTex); glUniform1i(ub["uScene"], 0);
        glUniform1f(ub["uTh"], pe.bloomThreshold); glUniform1f(ub["uKnee"], pe.bloomSoftKnee);
        postDrawTri();
        // 2) two blur iterations (H then V), ping-pong A <-> B; the second iteration widens the glow
        glUseProgram(post_.prog[1]); glUniform1i(ul["uTex"], 0);
        for (int it = 0; it < 2; ++it) {
            const float spread = pe.bloomRadius * (it == 0 ? 1.0f : 1.8f);
            glBindFramebuffer(GL_FRAMEBUFFER, post_.b.fbo); glViewport(0, 0, post_.b.w, post_.b.h);
            glBindTexture(GL_TEXTURE_2D, post_.a.tex);
            glUniform2f(ul["uDir"], spread / float(post_.a.w), 0.f);
            postDrawTri();
            glBindFramebuffer(GL_FRAMEBUFFER, post_.a.fbo); glViewport(0, 0, post_.a.w, post_.a.h);
            glBindTexture(GL_TEXTURE_2D, post_.b.tex);
            glUniform2f(ul["uDir"], 0.f, spread / float(post_.a.h));
            postDrawTri();
        }
        bloomTex = post_.a.tex;
    }
    // 3) composite to the host framebuffer, at the host's viewport: the scene texture is upscaled (LINEAR)
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(hostFbo));
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    const bool lean = post_.prog[3] && !bloomTex && pe.chromatic <= 0.00001f && pe.grain <= 0.0005f;
    if (lean) {
        auto& u = post_.uni[3];
        glUseProgram(post_.prog[3]);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, post_.sceneTex); glUniform1i(u["uScene"], 0);
        glUniform1f(u["uVig"], pe.vignette); glUniform1f(u["uSharp"], pe.sharpen);
        glUniform2f(u["uTexel"], 1.f / float(post_.w), 1.f / float(post_.h));
    } else {
        auto& u = post_.uni[2];
        glUseProgram(post_.prog[2]);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, post_.sceneTex); glUniform1i(u["uScene"], 0);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, bloomTex ? bloomTex : post_.sceneTex); glUniform1i(u["uBloom"], 1);
        glUniform1f(u["uBloomI"], bloomTex ? pe.bloomIntensity : 0.f);
        glUniform1f(u["uVig"], pe.vignette); glUniform1f(u["uCA"], pe.chromatic);
        glUniform1f(u["uGrain"], pe.grain); glUniform1f(u["uSharp"], pe.sharpen);
        glUniform2f(u["uTexel"], 1.f / float(post_.w), 1.f / float(post_.h)); glUniform1f(u["uTime"], pe.time);
    }
    postDrawTri();
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    glEnable(GL_DEPTH_TEST); glDepthMask(GL_TRUE); glEnable(GL_CULL_FACE);   // the Scene pass defaults (blend stays off)
    ++stats_.postFramesComposited;
}

uint32_t GlesBackend::planContractVersion() const { return FramePlan::kContractVersion; }

void GlesBackend::finishFrame() {
    if (cfg_.present) cfg_.present();
    frameOpen_ = false; passOpen_ = false;
}

}}  // namespace gfx::gl
