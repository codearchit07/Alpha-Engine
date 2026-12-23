// foundation/Profiler.cpp — see Profiler.h
#include "foundation/Profiler.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <new>
#include <unordered_map>
#include <vector>
#include <unistd.h>

namespace Prof {
namespace {

constexpr int    kPasses       = (int)Pass::Count;
constexpr int    kLines        = 13;
constexpr double kWindowSec    = 0.5;

// ---- accumulators: written by both threads, drained by the GL thread every window ----
std::atomic<uint64_t> gCpuNs[CpuCount];
std::atomic<uint64_t> gCpuMaxNs[CpuCount];
std::atomic<uint64_t> gDraws[kPasses];
std::atomic<uint64_t> gTris[kPasses];
std::atomic<uint64_t> gFill[kPasses];
std::atomic<uint64_t> gBinds;
std::atomic<uint64_t> gTouchedBytes;
std::atomic<uint64_t> gSkinned;
std::atomic<uint64_t> gCull[CullCount];
std::atomic<uint64_t> gGpuNs[GpuSegCount];
std::atomic<uint64_t> gGpuFrames;
std::atomic<uint64_t> gFinishNs;
std::atomic<uint64_t> gFinishSamples;
std::atomic<uint64_t> gSimTicks;
std::atomic<uint64_t> gFrames;
std::atomic<int>      gPass{0};
std::atomic<int>      gGpuMode{0};
std::atomic<bool>     gEnabled{false};

// ---- heap counters (index 0 = any non-GL thread, 1 = the GL thread) ----
std::atomic<uint64_t> gAllocs[2];
std::atomic<uint64_t> gAllocBytes[2];
std::atomic<uint64_t> gFrees[2];
thread_local int      tlSlot = 0;

// ---- GL-thread-only state ----
std::unordered_map<unsigned, uint32_t> gTexBytes;   // registered texture id -> bytes
std::vector<unsigned>                  gTouched;    // distinct textures bound this frame (small: linear search)
uint64_t                               gWindowStart = 0;
uint64_t                               gTotalTexBytes = 0;

std::mutex  gLinesMutex;
std::string gLines[kLines];

inline void addMax(std::atomic<uint64_t>& m, uint64_t v) {
    uint64_t cur = m.load(std::memory_order_relaxed);
    while (v > cur && !m.compare_exchange_weak(cur, v, std::memory_order_relaxed)) {}
}

double rssMb() {
    FILE* f = fopen("/proc/self/statm", "r");
    if (!f) return 0.0;
    long size = 0, res = 0;
    if (fscanf(f, "%ld %ld", &size, &res) != 2) res = 0;
    fclose(f);
    return (double)res * (double)sysconf(_SC_PAGESIZE) / 1048576.0;
}

inline uint64_t take(std::atomic<uint64_t>& a) { return a.exchange(0, std::memory_order_relaxed); }

// Called on the GL thread when the window has elapsed: drains the accumulators and writes the report lines.
void roll(uint64_t now) {
    const double secs   = (double)(now - gWindowStart) / 1e9;
    const uint64_t frames = take(gFrames);
    gWindowStart = now;
    if (frames == 0 || secs <= 0.0) return;
    const double f = (double)frames;

    double cpu[CpuCount], cpuMax[CpuCount];
    uint64_t simTicks = take(gSimTicks);
    const double ticks = simTicks ? (double)simTicks : 1.0;
    for (int i = 0; i < CpuCount; i++) {
        const double sum = (double)take(gCpuNs[i]) / 1e6;
        cpuMax[i] = (double)take(gCpuMaxNs[i]) / 1e6;
        const bool simSide = (i == CpuPhysics || i == CpuScripts || i == CpuSimTick || i == CpuLockSim);
        cpu[i] = sum / (simSide ? ticks : f);
    }
    // physics runs once per fixed step, several (or none) per tick: report per tick
    uint64_t draws[kPasses], tris[kPasses], fill[kPasses];
    for (int p = 0; p < kPasses; p++) { draws[p] = take(gDraws[p]); tris[p] = take(gTris[p]); fill[p] = take(gFill[p]); }
    const double binds   = (double)take(gBinds) / f;
    const double touched = (double)take(gTouchedBytes) / f / 1048576.0;
    const double skinned = (double)take(gSkinned) / f;
    double cull[CullCount];
    for (int i = 0; i < CullCount; i++) cull[i] = (double)take(gCull[i]) / f;

    const uint64_t gpuFrames = take(gGpuFrames);
    double gpuMs[GpuSegCount];
    for (int g = 0; g < GpuSegCount; g++) { const double ns = (double)take(gGpuNs[g]); gpuMs[g] = gpuFrames ? ns / 1e6 / (double)gpuFrames : 0.0; }
    const double gpuTotal = gpuMs[GpuShadow] + gpuMs[GpuScene] + gpuMs[GpuPost] + gpuMs[GpuUi];
    const uint64_t finSamples = take(gFinishSamples);
    const double finishMs = finSamples ? (double)take(gFinishNs) / 1e6 / (double)finSamples : (take(gFinishNs), 0.0);
    const int gpuMode = gGpuMode.load(std::memory_order_relaxed);

    uint64_t allocs[2], bytes[2], frees[2];
    for (int t = 0; t < 2; t++) { allocs[t] = take(gAllocs[t]); bytes[t] = take(gAllocBytes[t]); frees[t] = take(gFrees[t]); }

    const double frameMs = secs * 1000.0 / f;
    const double sceneOnly = cpu[CpuScene] - cpu[CpuShadow] - cpu[CpuAnim];

    char b[kLines][96];
    int n = 0;
    snprintf(b[n++], sizeof b[0], "FPS %.0f  frame %.1f ms  sim %.0f/s", 1000.0 / frameMs, frameMs, (double)simTicks / secs);
    snprintf(b[n++], sizeof b[0], "CPU submit %.1f ms  (worst %.1f)", cpu[CpuRender], cpuMax[CpuRender]);
    snprintf(b[n++], sizeof b[0], " shadow %.1f scene %.1f anim %.1f post %.1f ui %.1f", cpu[CpuShadow], sceneOnly < 0 ? 0.0 : sceneOnly,
             cpu[CpuAnim], cpu[CpuPost], cpu[CpuUi]);
    if (!gEnabled.load(std::memory_order_relaxed))      snprintf(b[n++], sizeof b[0], "GPU  (profiler off)");
    else if (gpuMode == 1 && gpuFrames)                 snprintf(b[n++], sizeof b[0], "GPU %.1f  sh %.1f sc %.1f post %.1f ui %.1f", gpuTotal, gpuMs[GpuShadow], gpuMs[GpuScene], gpuMs[GpuPost], gpuMs[GpuUi]);
    else if (gpuMode == 2 && finSamples)                snprintf(b[n++], sizeof b[0], "GPU still busy %.1f ms after submit", finishMs);
    else                                                snprintf(b[n++], sizeof b[0], "GPU  measuring...");
    snprintf(b[n++], sizeof b[0], "Draws %.0f  shadow %.0f scene %.0f post %.0f ui %.0f", (double)(draws[0] + draws[1] + draws[2] + draws[3]) / f,
             (double)draws[(int)Pass::Shadow] / f, (double)draws[(int)Pass::Scene] / f, (double)draws[(int)Pass::Post] / f, (double)draws[(int)Pass::Ui] / f);
    snprintf(b[n++], sizeof b[0], "Tris %.1fk  (shadow %.1fk scene %.1fk)", (double)(tris[0] + tris[1] + tris[2] + tris[3]) / f / 1000.0,
             (double)tris[(int)Pass::Shadow] / f / 1000.0, (double)tris[(int)Pass::Scene] / f / 1000.0);
    snprintf(b[n++], sizeof b[0], "Tex binds %.0f  touched %.1f MB  total %.0f MB", binds, touched, (double)gTotalTexBytes / 1048576.0);
    snprintf(b[n++], sizeof b[0], "Fill  shadow %.2f Mpx  scene %.2f Mpx /frame", (double)fill[(int)Pass::Shadow] / f / 1e6,
             (double)fill[(int)Pass::Scene] / f / 1e6);
    snprintf(b[n++], sizeof b[0], "Anim+skin %.2f ms  skinned %.0f  lock %.1f/%.1f", cpu[CpuAnim], skinned, cpu[CpuLockGl], cpu[CpuLockSim]);
    snprintf(b[n++], sizeof b[0], "Physics %.2f ms/tick (worst step %.2f)", cpu[CpuPhysics], cpuMax[CpuPhysics]);
    snprintf(b[n++], sizeof b[0], "Scripts %.2f ms/tick  whole tick %.2f (worst %.1f)", cpu[CpuScripts], cpu[CpuSimTick], cpuMax[CpuSimTick]);
    snprintf(b[n++], sizeof b[0], "Mem %.0f MB  new/frame GL %.0f sim %.0f  %.2f MB", rssMb(), (double)allocs[1] / f,
             (double)allocs[0] / f, (double)(bytes[0] + bytes[1]) / f / 1048576.0);
    snprintf(b[n++], sizeof b[0], "Cull %.0f chunks  fr -%.0f far -%.0f px -%.0f  lod %.0f", cull[CullChunks], cull[CullFrustum], cull[CullDistance],
             cull[CullSize], cull[CullLod]);
    (void)frees;

    std::lock_guard<std::mutex> lk(gLinesMutex);
    for (int i = 0; i < kLines; i++) gLines[i] = (i < n) ? b[i] : "";
}

}  // namespace

void addCpuNs(Cpu slot, uint64_t ns) {
    gCpuNs[slot].fetch_add(ns, std::memory_order_relaxed);
    addMax(gCpuMaxNs[slot], ns);
}
void setPass(Pass p) { gPass.store((int)p, std::memory_order_relaxed); }
void countDraw(unsigned mode, int count) {
    const int p = gPass.load(std::memory_order_relaxed);
    gDraws[p].fetch_add(1, std::memory_order_relaxed);
    int t = 0;
    if (mode == 4) t = count / 3;                 // GL_TRIANGLES
    else if (mode == 5 || mode == 6) t = count - 2;   // GL_TRIANGLE_STRIP / FAN
    if (t > 0) gTris[p].fetch_add((uint64_t)t, std::memory_order_relaxed);
}
void countTexBind(unsigned tex) {
    gBinds.fetch_add(1, std::memory_order_relaxed);
    for (unsigned t : gTouched) if (t == tex) return;
    gTouched.push_back(tex);
}
void registerTexture(unsigned tex, int w, int h, float bpp, bool mips) {
    if (!tex || w <= 0 || h <= 0) return;
    const uint32_t bytes = (uint32_t)((double)w * h * bpp * (mips ? 1.33 : 1.0));   // +1/3 for a mip chain (render targets have none)
    auto it = gTexBytes.find(tex);
    if (it != gTexBytes.end()) { gTotalTexBytes -= it->second; it->second = bytes; }
    else gTexBytes.emplace(tex, bytes);
    gTotalTexBytes += bytes;
}
void addFillPixels(Pass p, long long px) { if (px > 0) gFill[(int)p].fetch_add((uint64_t)px, std::memory_order_relaxed); }
void countSkinnedDraw() { gSkinned.fetch_add(1, std::memory_order_relaxed); }
void countCull(Cull what, int n) { gCull[what].fetch_add((uint64_t)n, std::memory_order_relaxed); }

void beginFrame() {
    tlSlot = 1;                                   // this thread is the GL thread (the heap counters split by it)
    // the textures bound during the PREVIOUS frame: what they weigh is that frame's "touched" bytes
    uint64_t bytes = 0;
    for (unsigned t : gTouched) { auto it = gTexBytes.find(t); if (it != gTexBytes.end()) bytes += it->second; }
    gTouched.clear();
    if (bytes) gTouchedBytes.fetch_add(bytes, std::memory_order_relaxed);
    gPass.store((int)Pass::Scene, std::memory_order_relaxed);

    const uint64_t now = nowNs();
    if (gWindowStart == 0) gWindowStart = now;
    // roll BEFORE this frame is counted: the window only holds frames that are complete (their CPU time is in)
    if ((double)(now - gWindowStart) / 1e9 >= kWindowSec) roll(now);
    gFrames.fetch_add(1, std::memory_order_relaxed);
}
void noteSimTick() { gSimTicks.fetch_add(1, std::memory_order_relaxed); }

void addGpuFrame(const uint64_t ns[GpuSegCount]) {
    for (int g = 0; g < GpuSegCount; g++) gGpuNs[g].fetch_add(ns[g], std::memory_order_relaxed);
    gGpuFrames.fetch_add(1, std::memory_order_relaxed);
}
void addGpuFinishNs(uint64_t ns) {
    gFinishNs.fetch_add(ns, std::memory_order_relaxed);
    gFinishSamples.fetch_add(1, std::memory_order_relaxed);
}
void setGpuMode(int mode) { gGpuMode.store(mode, std::memory_order_relaxed); }
void setEnabled(bool on) { gEnabled.store(on, std::memory_order_relaxed); }
bool enabled() { return gEnabled.load(std::memory_order_relaxed); }

int lineCount() { return kLines; }
std::string line(int i) {
    if (i < 0 || i >= kLines) return std::string();
    std::lock_guard<std::mutex> lk(gLinesMutex);
    return gLines[i];
}

}  // namespace Prof

// ── heap counters: every global new / delete of the engine's own code is counted (and nothing else changes: malloc / free underneath) ──
#ifndef ALPHA_NO_ALLOC_COUNT
namespace {
inline void* countedAlloc(std::size_t n) {
    void* p = std::malloc(n ? n : 1);
    if (p) {
        const int s = Prof::tlSlot;
        Prof::gAllocs[s].fetch_add(1, std::memory_order_relaxed);
        Prof::gAllocBytes[s].fetch_add((uint64_t)n, std::memory_order_relaxed);
    }
    return p;
}
inline void countedFree(void* p) {
    if (!p) return;
    Prof::gFrees[Prof::tlSlot].fetch_add(1, std::memory_order_relaxed);
    std::free(p);
}
}  // namespace

void* operator new(std::size_t n) {
    void* p = countedAlloc(n);
#if defined(__cpp_exceptions)
    if (!p) throw std::bad_alloc();
#else
    if (!p) std::abort();
#endif
    return p;
}
void* operator new[](std::size_t n) {
    void* p = countedAlloc(n);
#if defined(__cpp_exceptions)
    if (!p) throw std::bad_alloc();
#else
    if (!p) std::abort();
#endif
    return p;
}
void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return countedAlloc(n); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return countedAlloc(n); }
void operator delete(void* p) noexcept { countedFree(p); }
void operator delete[](void* p) noexcept { countedFree(p); }
void operator delete(void* p, std::size_t) noexcept { countedFree(p); }
void operator delete[](void* p, std::size_t) noexcept { countedFree(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { countedFree(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { countedFree(p); }
#endif  // ALPHA_NO_ALLOC_COUNT
