// =============================================================================
// foundation/Profiler.h — the engine's frame profiler (the box at the top left of the match HUD, Settings > Show FPS)
// =============================================================================
// WHAT IT MEASURES (all numbers are averages over a 0.5 s window, rebuilt by Prof::beginFrame on the GL thread):
//   CPU submit   GL thread: onRender in total, split into shadow passes / scene / animation+skinning / post effects / UI
//   GPU          EXT_disjoint_timer_query around the shadow passes and around the rest of the frame (when the device has it);
//                otherwise a glFinish() sample every few frames = how long the GPU was still busy AFTER the CPU finished submitting
//   Draw calls   per pass (shadow / scene / post / ui) and triangles submitted
//   Textures     binds per frame, the registered size of the textures touched per frame (a bandwidth estimate: it is what had to be
//                READ at least once), and the total registered texture memory; plus the pixels the render targets write per frame
//   Animation    CPU time in the animation + skinning update (GL thread) and the number of skinned draws
//   Physics      sim thread: TDWorld::fixedUpdate per sim tick (average and worst), plus the scripts' time
//   Memory       heap allocations / frees / bytes per frame on both threads (global operator new is counted), resident set size
// The counters are a few relaxed atomic adds, so they stay on; only the GPU queries / glFinish sampling need setEnabled(true).
// =============================================================================
#pragma once
#include <chrono>
#include <cstdint>
#include <string>

namespace Prof {

enum Cpu : int {
    CpuRender = 0,   // GL thread: the whole onRender (shadow + scene + animation + post + ui)
    CpuShadow,       // GL thread: all shadow passes (near / mid / far) - a part of the scene time
    CpuScene,        // GL thread: TDWorld::render (includes shadow and anim)
    CpuAnim,         // GL thread: animation update + skinning (updateAnimatedNodes)
    CpuPost,         // GL thread: post-process composite
    CpuUi,           // GL thread: UI drawing
    CpuPhysics,      // sim thread: TDWorld::fixedUpdate, per fixed step
    CpuScripts,      // sim thread: ScriptSystem Move / FixedUpdate / Update / LateUpdate
    CpuSimTick,      // sim thread: one whole simulation tick
    CpuLockGl,       // GL thread: time waiting to take SimLock before drawing (per frame)
    CpuLockSim,      // sim thread: time waiting to take SimLock before a tick (per tick)
    CpuCount
};
enum class Pass : int { Scene = 0, Shadow, Post, Ui, Count };
enum Gpu : int { GpuShadow = 0, GpuScene, GpuPost, GpuUi, GpuSegCount };   // GPU time is measured per segment of the frame

inline uint64_t nowNs() {
    return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void addCpuNs(Cpu slot, uint64_t ns);

struct Scope {
    Cpu      slot;
    uint64_t t0;
    explicit Scope(Cpu s) : slot(s), t0(nowNs()) {}
    ~Scope() { addCpuNs(slot, nowNs() - t0); }
};
#define PROF_CAT2(a, b) a##b
#define PROF_CAT(a, b) PROF_CAT2(a, b)
#define PROF_SCOPE(slot) ::Prof::Scope PROF_CAT(profScope_, __LINE__)(slot)

// ---- counters (GL thread unless noted) ----
void setPass(Pass p);                                   // draws / fill are attributed to this pass from now on
void countDraw(unsigned glMode, int count);             // one draw call of `count` indices / vertices (triangles are worked out from the mode)
void countTexBind(unsigned glTexture);                  // a texture is about to be sampled this frame
void registerTexture(unsigned glTexture, int w, int h, float bytesPerPixel, bool mips = true);   // its size, for the touched / resident totals
void addFillPixels(Pass p, long long pixels);           // pixels a render target will write this frame
void countSkinnedDraw();
enum Cull : int { CullChunks = 0, CullFrustum, CullDistance, CullSize, CullLod, CullCount };   // static chunks: seen / out of the frustum / too far / too small / drawn as LOD
void countCull(Cull what, int n = 1);

// ---- frame boundaries ----
void beginFrame();                                      // GL thread, first thing of every rendered frame (also marks the thread)
void noteSimTick();                                     // sim thread, once per simulation tick

// ---- GPU side (render/GpuProfiler.cpp feeds these) ----
void addGpuFrame(const uint64_t ns[GpuSegCount]);        // one frame's GPU time per segment, from timer queries
void addGpuFinishNs(uint64_t ns);                       // fallback: time glFinish() waited
void setGpuMode(int mode);                              // 0 unknown / none, 1 timer queries, 2 glFinish sampling

void setEnabled(bool on);                               // the HUD box is visible: the GPU timing is only done while it is
bool enabled();

// ---- the report (read from the script thread) ----
int         lineCount();
std::string line(int i);

}  // namespace Prof
