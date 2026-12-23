// app/GfxDemo.cpp - GL glue of the visual demo (see GfxDemoScene.h). The whole file is empty unless built with -DALPHA_GFX_DEMO.
#ifdef ALPHA_GFX_DEMO
#include <GLES2/gl2.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <memory>
#include <vector>
#include "app/GfxDemo.h"
#include "app/GfxDemoScene.h"
#include "backend/gl/GlesBackend.h"
#include "extension/graphics/GraphicsInstance.h"
#include "foundation/Log.h"

// The engine compiles LOGI/LOGD out (foundation/Log.h): only LOGW/LOGE are kept, in <base>/files/logs/engine.log. The demo's own lines must be visible, so they use LOGW.
#define DEMO_LOG(...) LOGW(__VA_ARGS__)

namespace gfxdemo {
namespace {
using Clock = std::chrono::steady_clock;
inline double msBetween(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

// ---- sky A/B: same scene, same device, same run. Conditions (sun off in all): off = no Sky pass; full = the dome after the opaque scene (normal); first = the dome
// BEFORE the opaque scene; tiny = one small triangle (~0.5% of the screen) after the opaque scene; last = the dome after the blended glass; quad = a 2-triangle far-plane quad. Measured per window WITHOUT glFinish (it perturbs the frame rate): the GPU execution time of
// every frame from a GL_EXT_disjoint_timer_query time-elapsed query (when the driver has it) and the wall-clock interval between frames.
constexpr float kAbWarmup = 3.f, kAbWindow = 3.f, kAbSettle = 0.5f;   // seconds: warmup, window length, samples ignored right after a switch
constexpr int kAbWindows = 12, kAbConds = 6;
const int kAbCond[kAbWindows] = {0, 1, 2, 3, 4, 5, 5, 4, 3, 2, 1, 0};     // = Scene::SkyMode values; palindromic so drift cancels
const char* const kAbName[kAbConds] = {"off", "full", "first", "tiny", "last", "quad"};
struct SkyAb {
    bool enabled = true, done = false; int idx = -1, closed = 0;
    std::vector<double> gpu[kAbWindows], frame[kAbWindows];            // per window: GPU ms of a frame / ms between frames
};

// GL_EXT_disjoint_timer_query through a resolver (eglGetProcAddress by default; the host test injects its own). The functions are never linked directly.
constexpr GLenum kTimeElapsed = 0x88BF, kQueryResult = 0x8866, kQueryAvailable = 0x8867, kGpuDisjoint = 0x8FBB;
ProcResolver gResolver = nullptr;
void* defaultResolve(const char* name) {
    typedef void* (*GetProc)(const char*);
    static GetProc gp = [] { void* h = dlopen("libEGL.so", RTLD_NOW | RTLD_LOCAL); return h ? reinterpret_cast<GetProc>(dlsym(h, "eglGetProcAddress")) : static_cast<GetProc>(nullptr); }();
    return gp ? gp(name) : nullptr;
}
struct GpuTimer {
    bool tried = false, ok = false;
    void (*gen)(GLsizei, GLuint*) = nullptr; void (*begin)(GLenum, GLuint) = nullptr; void (*end)(GLenum) = nullptr;
    void (*getU)(GLuint, GLenum, GLuint*) = nullptr; void (*get64)(GLuint, GLenum, uint64_t*) = nullptr;
    GLuint id[8] = {}; bool pending[8] = {}; int win[8] = {}; int active = -1;
};
struct Demo {
    gfx::InstanceIdAllocator ids;
    std::unique_ptr<gfx::GraphicsInstance> inst;
    gfx::gl::GlesBackend* backend = nullptr;
    Scene scene;
    Demo() {
#ifdef GFXDEMO_FOLIAGE
        scene.instOn = true;   // stage 9.8: compile the demo with -DGFXDEMO_FOLIAGE to draw a field of instanced boxes (needs ES 3 or EXT/ANGLE_instanced_arrays)
#endif
#ifdef GFXDEMO_POST
        scene.postOn = true;   // stage 9.7: compile the demo with -DGFXDEMO_POST to draw through the post effects (bloom, vignette, sharpen)
#endif
    }
    int w = 0, h = 0; bool glInfoPending = false;
    bool resources = false;
    float t = 0.f, logT = 0.f; uint32_t frames = 0, bad = 0;
    // performance counters for the once-a-second `gfxperf:` line (CPU times of this thread; one glFinish sample per second for the GPU side)
    double sumDt = 0, sumPlan = 0, sumExec = 0, sumTotal = 0, maxTotal = 0, gpuDrain = -1; uint32_t n = 0, drawBase = 0;
    SkyAb ab; GpuTimer timer; Clock::time_point lastRender; bool haveLast = false;
};
Demo gDemo;
}  // namespace

namespace {
struct Stat { double mean = 0, median = 0, mn = 0, mx = 0, p95 = 0; size_t n = 0; };
Stat statOf(std::vector<double> v) {
    Stat r; if (v.empty()) return r;
    std::sort(v.begin(), v.end()); double sum = 0; for (double x : v) sum += x;
    r.n = v.size(); r.mean = sum / double(v.size()); r.mn = v.front(); r.mx = v.back();
    r.median = (v.size() % 2) ? v[v.size() / 2] : 0.5 * (v[v.size() / 2 - 1] + v[v.size() / 2]);
    r.p95 = v[std::min(v.size() - 1, size_t(double(v.size()) * 0.95))];
    return r;
}
// closes window k (logs it); called once the next window is past its settle time, so the last GPU results of window k have arrived
void abCloseWindow(SkyAb& ab, int k) {
    const Stat f = statOf(ab.frame[k]), g = statOf(ab.gpu[k]);
    char gbuf[120];
    if (g.n) std::snprintf(gbuf, sizeof gbuf, "gpuMs n=%u mean=%.2f median=%.2f min=%.2f max=%.2f", unsigned(g.n), g.mean, g.median, g.mn, g.mx);
    else std::snprintf(gbuf, sizeof gbuf, "gpuMs n=0 (no timer results)");
    DEMO_LOG("gfxab: window=%d sky=%s frames=%u fps=%.1f frameMs mean=%.2f median=%.2f p95=%.2f | %s", k + 1, kAbName[kAbCond[k]], unsigned(f.n), f.mean > 0 ? 1000.0 / f.mean : 0.0, f.mean, f.median, f.p95, gbuf);
}
void abFinish(SkyAb& ab, bool timerOk) {
    std::vector<double> gpu[kAbConds], frame[kAbConds];
    for (int k = 0; k < kAbWindows; ++k) { const int c = kAbCond[k]; gpu[c].insert(gpu[c].end(), ab.gpu[k].begin(), ab.gpu[k].end()); frame[c].insert(frame[c].end(), ab.frame[k].begin(), ab.frame[k].end()); }
    Stat g[kAbConds], f[kAbConds]; for (int c = 0; c < kAbConds; ++c) { g[c] = statOf(gpu[c]); f[c] = statOf(frame[c]); }
    const auto fps = [](const Stat& s) { return s.mean > 0 ? 1000.0 / s.mean : 0.0; };
    char line[900]; int n = std::snprintf(line, sizeof line, "gfxab: RESULT gpuTimer=%s", timerOk ? "available" : "unavailable");
    for (int c = 0; c < kAbConds && n > 0 && n < int(sizeof line); ++c) n += std::snprintf(line + n, sizeof line - size_t(n), " | %s fps=%.1f frameMs=%.2f gpuMs=%.2f(n=%u)", kAbName[c], fps(f[c]), f[c].mean, g[c].mean, unsigned(g[c].n));
    DEMO_LOG("%s", line);
    n = std::snprintf(line, sizeof line, "gfxab: RESULT cost vs off");
    for (int c = 1; c < kAbConds && n > 0 && n < int(sizeof line); ++c) n += std::snprintf(line + n, sizeof line - size_t(n), " | %s: gpuMs=%+.2f frameMs=%+.2f fps=%+.1f", kAbName[c], g[c].mean - g[0].mean, f[c].mean - f[0].mean, fps(f[c]) - fps(f[0]));
    DEMO_LOG("%s (gpuMs = GPU execution time of the frame; frameMs = time between frames; no glFinish inside the windows)", line);
    ab.done = true;
}
// ---- GPU timer queries (one time-elapsed query around the whole frame; results are collected a few frames later without ever waiting)
void timerInit(GpuTimer& t) {
    t.tried = true;
    const GLubyte* ex = glGetString(GL_EXTENSIONS);
    if (!ex || !std::strstr(reinterpret_cast<const char*>(ex), "GL_EXT_disjoint_timer_query")) return;
    ProcResolver r = gResolver ? gResolver : defaultResolve;
    t.gen = reinterpret_cast<void (*)(GLsizei, GLuint*)>(r("glGenQueriesEXT")); t.begin = reinterpret_cast<void (*)(GLenum, GLuint)>(r("glBeginQueryEXT"));
    t.end = reinterpret_cast<void (*)(GLenum)>(r("glEndQueryEXT")); t.getU = reinterpret_cast<void (*)(GLuint, GLenum, GLuint*)>(r("glGetQueryObjectuivEXT"));
    t.get64 = reinterpret_cast<void (*)(GLuint, GLenum, uint64_t*)>(r("glGetQueryObjectui64vEXT"));
    if (!t.gen || !t.begin || !t.end || !t.getU || !t.get64) return;
    t.gen(8, t.id); GLint dis = 0; glGetIntegerv(kGpuDisjoint, &dis); (void)glGetError();     // clears the disjoint flag
    t.ok = true;
}
void timerBegin(GpuTimer& t, int win) {
    if (!t.ok) return;
    for (int i = 0; i < 8; ++i) if (!t.pending[i]) { t.begin(kTimeElapsed, t.id[i]); t.pending[i] = true; t.win[i] = win; t.active = i; return; }
}
void timerEnd(GpuTimer& t) { if (t.active >= 0) { t.end(kTimeElapsed); t.active = -1; } }
void timerPoll(GpuTimer& t, SkyAb& ab) {
    if (!t.ok) return;
    for (int i = 0; i < 8; ++i) {
        if (!t.pending[i] || i == t.active) continue;
        GLuint avail = 0; t.getU(t.id[i], kQueryAvailable, &avail); if (!avail) continue;
        uint64_t ns = 0; t.get64(t.id[i], kQueryResult, &ns); t.pending[i] = false;
        GLint dis = 0; glGetIntegerv(kGpuDisjoint, &dis); if (dis) continue;                  // the GPU was reset/throttled during the query: the number is meaningless
        if (t.win[i] >= 0 && t.win[i] < kAbWindows) ab.gpu[t.win[i]].push_back(double(ns) * 1e-6);
    }
}
}  // namespace

// One line about the GPU: the A/B numbers mean little without knowing which GPU, how deep the depth buffer is and how wide mediump really is.
void logGlInfo(int w, int h) {
    const auto str = [](GLenum n) { const GLubyte* p = glGetString(n); return p ? reinterpret_cast<const char*>(p) : "?"; };
    GLint depthBits = 0, samples = 0; glGetIntegerv(GL_DEPTH_BITS, &depthBits); glGetIntegerv(GL_SAMPLES, &samples);
    GLint mr[2] = {0, 0}, mp = 0, hr[2] = {0, 0}, hp = 0;
    glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_MEDIUM_FLOAT, mr, &mp);
    glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, GL_HIGH_FLOAT, hr, &hp);
    DEMO_LOG("gfxdemo: gl renderer=%s vendor=%s version=%s depthBits=%d samples=%d surface=%dx%d fragMediump(range=%d precision=%d) fragHighp(range=%d precision=%d)", str(GL_RENDERER), str(GL_VENDOR), str(GL_VERSION), int(depthBits), int(samples), w, h, int(mr[1]), int(mp), int(hr[1]), int(hp));
    (void)glGetError();     // these queries are optional on odd drivers; never leave an error behind for the frame
}

void onContext() {
    Demo& d = gDemo;
    if (!d.inst) {
        auto be = std::make_unique<gfx::gl::GlesBackend>(); be->setProcLoader(gResolver ? gResolver : &defaultResolve);   // stage 9.8: instancing entry points
                    // the host (GLSurfaceView) swaps: no present callback
        d.backend = be.get();
        d.inst = gfx::createGraphicsInstance(std::move(be), gfx::GraphicsConfig(), d.ids);
        if (!d.inst) { LOGE("gfxdemo: could not create the graphics instance"); return; }
        DEMO_LOG("gfxdemo: graphics instance created");
    } else {
        d.inst->lifecycle().onContextLost();                        // the old context's objects are gone; retained resources come back below
        DEMO_LOG("gfxdemo: GL context recreated");
    }
    if (!d.inst->lifecycle().onSurfaceCreated()) { LOGE("gfxdemo: onSurfaceCreated failed"); return; }
    d.timer = GpuTimer();                                           // query objects belong to the old context
    d.glInfoPending = true;                                         // logged with the first frame (the surface size is known by then)
    if (!d.resources) {
        d.resources = d.scene.createResources(d.inst->service());
        DEMO_LOG("gfxdemo: scene resources %s", d.resources ? "created" : "FAILED");
    }
}

void onResize(int w, int h) { gDemo.w = w; gDemo.h = h; }

void render(float dt) {
    Demo& d = gDemo;
    if (!d.inst || !d.resources || d.w <= 1 || d.h <= 1) return;
    d.t += dt; d.logT += dt; d.sumDt += double(dt);
    const Clock::time_point t0 = Clock::now();
    const double interval = d.haveLast ? msBetween(d.lastRender, t0) : 0.0; d.lastRender = t0; d.haveLast = true;
    if (!d.timer.tried) timerInit(d.timer);
    glViewport(0, 0, d.w, d.h);
    glDepthMask(GL_TRUE); glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(Scene::skyR(), Scene::skyG(), Scene::skyB(), 1.f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (d.glInfoPending) { d.glInfoPending = false; logGlInfo(d.w, d.h); DEMO_LOG("gfxdemo: gpu timer queries %s", d.timer.ok ? "available (GL_EXT_disjoint_timer_query)" : "unavailable"); }
    SkyAb& ab = d.ab;
    bool abMeasuring = false;                                       // this frame lies inside a measurement window past its settle time
    if (ab.enabled && !ab.done && d.t >= kAbWarmup) {
        const int idx = int((d.t - kAbWarmup) / kAbWindow);
        if (idx >= kAbWindows) { while (ab.closed < kAbWindows) abCloseWindow(ab, ab.closed++); ab.idx = -1; abFinish(ab, d.timer.ok); }
        else {
            ab.idx = idx;
            abMeasuring = (d.t - kAbWarmup) - float(idx) * kAbWindow >= kAbSettle;
            if (abMeasuring) while (ab.closed < idx) abCloseWindow(ab, ab.closed++);
        }
    }
    { const bool inAb = ab.enabled && !ab.done && ab.idx >= 0;
      d.scene.skyMode = inAb ? kAbCond[ab.idx] : Scene::SkyFull; d.scene.skySun = !inAb; }
    if (abMeasuring) ab.frame[ab.idx].push_back(interval);
    timerBegin(d.timer, abMeasuring ? ab.idx : -1);
    gfx::IGraphicsService& g = d.inst->service();
    if (!g.beginFrame(uint32_t(d.w), uint32_t(d.h))) { ++d.bad; return; }
    const Clock::time_point t1 = Clock::now();
    const FrameReport rep = d.scene.submit(g, d.t, uint32_t(d.w), uint32_t(d.h));
    if (!rep.ok) ++d.bad;
    const Clock::time_point t2 = Clock::now();
    g.endFrame();
    g.finishFrame();                                                // the backend draws the plan here
    timerEnd(d.timer);
    const Clock::time_point t3 = Clock::now();
    timerPoll(d.timer, ab);
    ++d.frames; ++d.n;
    d.sumPlan += msBetween(t1, t2); d.sumExec += msBetween(t2, t3);
    const bool sample = d.logT >= 1.f;                              // the frame that closes the second also measures how long the GPU takes to drain
    if (sample) { glFinish(); d.gpuDrain = msBetween(t3, Clock::now()); }
    const double total = msBetween(t0, Clock::now()); d.sumTotal += total; if (total > d.maxTotal) d.maxTotal = total;
    if (sample) {                                                   // once a second: what the module did, in numbers
        d.logT = 0.f;
        const gfx::gl::GlesBackendStats& s = d.backend->stats();
        const double nn = d.n ? double(d.n) : 1.0;
        const uint32_t calls = s.sceneDrawCalls + s.shadowDrawCalls + s.skyDrawCalls;
        DEMO_LOG("gfxperf: fps=%.1f cpuMs/frame avg=%.2f max=%.2f (plan=%.2f execute=%.2f) gpuDrainMs=%.2f(glFinish sample) drawCalls/frame=%.1f (shadow=%u scene=%u sky=%u total) frames=%u",
             d.sumDt > 0 ? double(d.n) / d.sumDt : 0.0, d.sumTotal / nn, d.maxTotal, d.sumPlan / nn, d.sumExec / nn, d.gpuDrain,
             double(calls - d.drawBase) / nn, s.shadowDrawCalls, s.sceneDrawCalls, s.skyDrawCalls, d.frames);
        d.sumDt = d.sumPlan = d.sumExec = d.sumTotal = d.maxTotal = 0; d.n = 0; d.drawBase = calls;
        const gfx::GraphicsStats gs = g.stats();
        DEMO_LOG("gfxdemo: frames=%u badFrames=%u drawsAccepted=%u dropped(data=%u) rendered=%u notDrawn=%u skinned(scene=%u shadow=%u) shadowPasses=%u scenePasses=%u skyPasses=%u "
             "skipped(res=%u prog=%u palette=%u skinUnavail=%u shadowUnsup=%u noEnv=%u sky(res=%u prog=%u env=%u)) progFail=%u glErr=%u skinOk=%d shadowOk=%d",
             d.frames, d.bad, gs.drawsAccepted, gs.drawsDroppedData, s.planDrawsRendered, s.drawRequestsNotDrawn, s.sceneSkinnedDrawn, s.shadowSkinnedDrawn,
             s.shadowPassesDrawn, s.scenePassesDrawn, s.skyPassesDrawn, s.sceneSkippedResource, s.sceneSkippedNoProgram, s.sceneSkippedPalette, s.sceneSkippedSkinUnavailable,
             s.shadowSkippedUnsupported, s.sceneSkippedNoEnv, s.skySkippedResource, s.skySkippedNoProgram, s.skySkippedNoEnv, s.sceneProgramFailures, s.sceneGlErrors, d.backend->skinAvailable() ? 1 : 0, d.backend->shadowsSupported() ? 1 : 0);
        DEMO_LOG("gfxstreams: inst=%u/%llu instSkip=%u postFrames=%u postOff=%u flatDraws=%u flatVerts=%llu unlitDraws=%u verts=%llu streamsUploaded=%u bytes=%llu uploadFail=%u rejects=%u skips(invalid=%u litStream=%u skinStream=%u uploadFail=%u noContext=%u)",
             s.instancedDrawCalls, (unsigned long long)s.instancesDrawn, s.drawsSkippedInstancingUnavailable, s.postFramesComposited, s.postDisabled, s.flatDrawCalls, (unsigned long long)s.flatVerticesDrawn, s.unlitDrawCalls, (unsigned long long)s.unlitVerticesDrawn, s.streamsUploaded, (unsigned long long)s.streamBytesUploaded, s.streamUploadFailures, gs.rejectTotal,
             s.drawsSkippedInvalid, s.drawsSkippedLitStreamNotImplemented, s.drawsSkippedSkinnedStreamNotImplemented, s.streamDrawsSkippedUpload, s.planDrawsNoContext);
        const std::string& log = d.backend->lastSceneBuildLog();
        if (!log.empty()) LOGW("gfxdemo: scene program log: %s", log.c_str());
    }
}

void setGlProcResolver(ProcResolver r) { gResolver = r; gDemo.timer = GpuTimer(); }

void setSkyAb(bool enabled) { SkyAb fresh; fresh.enabled = enabled; gDemo.ab = fresh; gDemo.scene.skyMode = Scene::SkyFull; gDemo.scene.skySun = true; }

void shutdown() {
    Demo& d = gDemo;
    if (d.inst) { d.inst->lifecycle().onShutdown(true); d.inst.reset(); d.backend = nullptr; }
    d.resources = false;
    d.t = d.logT = 0.f; d.ab = SkyAb(); d.timer = GpuTimer(); d.haveLast = false; d.scene.skyMode = Scene::SkyFull; d.scene.skySun = true;     // a later start begins again (warmup, A/B)
}
}  // namespace gfxdemo
#endif  // ALPHA_GFX_DEMO
