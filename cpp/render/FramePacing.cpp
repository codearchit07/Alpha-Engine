// =============================================================================
// render/FramePacing.cpp  -  frame pacing (GL fences) and dynamic resolution
// =============================================================================
#include "render/FramePacing.h"
#include "foundation/EngineSettings.h"
#include "render/PostFX.h"
#include "foundation/Log.h"
#include <GLES2/gl2.h>
#include <EGL/egl.h>
#include <math.h>
#include <string.h>

namespace {

typedef struct __GLsync* Sync;
typedef Sync     (*PFN_FenceSync)(GLenum, GLbitfield);
typedef GLenum   (*PFN_ClientWaitSync)(Sync, GLbitfield, unsigned long long);
typedef void     (*PFN_DeleteSync)(Sync);

const GLenum kSyncGpuCommandsComplete = 0x9117;   // GL_SYNC_GPU_COMMANDS_COMPLETE
const GLbitfield kSyncFlushCommands   = 0x00000001; // GL_SYNC_FLUSH_COMMANDS_BIT

PFN_FenceSync      fnFence = nullptr;
PFN_ClientWaitSync fnWait  = nullptr;
PFN_DeleteSync     fnDel   = nullptr;
bool gProbed = false, gAvailable = false;

const int kMaxRing = 4;
Sync gRing[kMaxRing] = {};
int  gHead = 0;            // next slot to fill
int  gCount = 0;           // fences currently in flight

// dynamic resolution
float gSmoothMs   = 0.f;   // smoothed frame time
float gOverTime   = 0.f;   // seconds the frame has been over the target
float gUnderTime  = 0.f;   // seconds it has been comfortably under
float gScale      = 0.f;   // the scale in use (0 = not initialised)

void probe() {
    if (gProbed) return;
    gProbed = true;
    const char* ver = (const char*)glGetString(GL_VERSION);
    if (!ver || !strstr(ver, "OpenGL ES 3")) { LOGW("[Pacing] no ES 3 context: frame fences not available"); return; }
    fnFence = (PFN_FenceSync)eglGetProcAddress("glFenceSync");
    fnWait  = (PFN_ClientWaitSync)eglGetProcAddress("glClientWaitSync");
    fnDel   = (PFN_DeleteSync)eglGetProcAddress("glDeleteSync");
    gAvailable = fnFence && fnWait && fnDel;
    LOGW("[Pacing] frame fences %s", gAvailable ? "available" : "NOT available");
}

void dropRing() {
    for (int i = 0; i < kMaxRing; i++) { if (gRing[i] && fnDel) fnDel(gRing[i]); gRing[i] = nullptr; }
    gHead = 0; gCount = 0;
}

void adaptResolution(float dt) {
    const auto& r = gSettings.render;
    if (!r.dynamicResolution || dt <= 0.f || r.targetFps < 5.f) { gScale = 0.f; return; }
    float lo = r.minResolutionScale < 0.4f ? 0.4f : r.minResolutionScale;       // PostFX never goes below 0.4
    float hi = r.maxResolutionScale > 1.f ? 1.f : r.maxResolutionScale;
    if (hi < lo) hi = lo;
    if (gScale <= 0.f) {                                                          // first frame: start from the configured scale
        gScale = r.resolutionScale < lo ? lo : (r.resolutionScale > hi ? hi : r.resolutionScale);
        gSmoothMs = dt * 1000.f;
    }
    const float ms = dt * 1000.f;
    gSmoothMs += (ms - gSmoothMs) * 0.1f;                                         // smoothed over ~10 frames
    const float targetMs = 1000.f / r.targetFps;
    if (gSmoothMs > targetMs * 1.08f)      { gOverTime += dt; gUnderTime = 0.f; }
    else if (gSmoothMs < targetMs * 0.78f) { gUnderTime += dt; gOverTime = 0.f; }
    else                                   { gOverTime = 0.f; gUnderTime = 0.f; }
    float next = gScale;
    if (gOverTime  > 0.5f && gScale > lo) { next = gScale - 0.05f; gOverTime = 0.f; }     // react quickly to a heavy view
    if (gUnderTime > 3.0f && gScale < hi) { next = gScale + 0.05f; gUnderTime = 0.f; }    // recover slowly: no oscillation
    next = next < lo ? lo : (next > hi ? hi : next);
    if (fabsf(next - gScale) > 1e-4f) {
        gScale = next;
        PostFX::Get().resolutionScale = gScale;                                   // the next PostFX::Begin rebuilds the scene target at this size
        gSettings.render.resolutionScale = gScale;
        LOGW("[DRS] %.1f ms smoothed (target %.1f): resolution scale %.2f", gSmoothMs, targetMs, gScale);
    }
}

} // namespace

namespace FramePacing {

void beginFrame(float frameDt) {
    probe();
    adaptResolution(frameDt);
    const int maxInFlight = gSettings.render.maxFramesInFlight;
    if (!gAvailable || maxInFlight <= 0) { if (gCount) dropRing(); return; }
    const int limit = maxInFlight > kMaxRing ? kMaxRing : maxInFlight;
    while (gCount >= limit) {                                      // the oldest frame still in flight must be done before a new one starts
        const int oldest = (gHead - gCount + kMaxRing) % kMaxRing;
        if (gRing[oldest]) {
            fnWait(gRing[oldest], kSyncFlushCommands, 50ull * 1000ull * 1000ull);      // at most 50 ms: a stuck GPU must not freeze the app
            fnDel(gRing[oldest]);
            gRing[oldest] = nullptr;
        }
        gCount--;
    }
}

void endFrame() {
    if (!gAvailable || gSettings.render.maxFramesInFlight <= 0) return;
    if (gCount >= kMaxRing) return;                                 // cannot happen (beginFrame drains to the limit); never overwrite a live fence
    Sync s = fnFence(kSyncGpuCommandsComplete, 0);
    glFlush();                                                      // the fence only signals once its commands have been submitted
    gRing[gHead] = s;
    gHead = (gHead + 1) % kMaxRing;
    gCount++;
}

void onContextLost() {
    for (int i = 0; i < kMaxRing; i++) gRing[i] = nullptr;          // the context is gone: deleting would hit unrelated objects
    gHead = 0; gCount = 0;
    gProbed = false; gAvailable = false; gScale = 0.f;
}

} // namespace FramePacing
