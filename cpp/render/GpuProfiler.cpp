// render/GpuProfiler.cpp — see GpuProfiler.h
#include "render/GpuProfiler.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <cstring>
#include <deque>
#include <vector>

namespace GpuProf {
namespace {

typedef void (*PfnGen)(GLsizei, GLuint*);
typedef void (*PfnBegin)(GLenum, GLuint);
typedef void (*PfnEnd)(GLenum);
typedef void (*PfnGetI)(GLuint, GLenum, GLint*);
typedef void (*PfnGetU64)(GLuint, GLenum, unsigned long long*);

constexpr GLenum kTimeElapsed = 0x88BF;   // GL_TIME_ELAPSED_EXT
constexpr GLenum kResult      = 0x8866;   // GL_QUERY_RESULT_EXT
constexpr GLenum kResultAvail = 0x8867;   // GL_QUERY_RESULT_AVAILABLE_EXT
constexpr GLenum kDisjoint    = 0x8FBB;   // GL_GPU_DISJOINT_EXT

struct Pending { GLuint q; int seg; unsigned frame; };

bool     sInit = false;
bool     sOk = false;
PfnGen   pGen = nullptr;
PfnBegin pBegin = nullptr;
PfnEnd   pEnd = nullptr;
PfnGetI  pGetI = nullptr;
PfnGetU64 pGetU64 = nullptr;

std::vector<GLuint>   sFree;
std::deque<Pending>   sPending;
GLuint   sActiveQ = 0;
int      sActiveSeg = -1;
unsigned sFrame = 0;
unsigned sGroupFrame = 0;
bool     sGroupOpen = false;
uint64_t sGroupNs[Prof::GpuSegCount] = {};

void init() {
    sInit = true;
    const char* ext = (const char*)glGetString(GL_EXTENSIONS);
    if (ext && strstr(ext, "GL_EXT_disjoint_timer_query")) {
        pGen    = (PfnGen)eglGetProcAddress("glGenQueriesEXT");
        pBegin  = (PfnBegin)eglGetProcAddress("glBeginQueryEXT");
        pEnd    = (PfnEnd)eglGetProcAddress("glEndQueryEXT");
        pGetI   = (PfnGetI)eglGetProcAddress("glGetQueryObjectivEXT");
        pGetU64 = (PfnGetU64)eglGetProcAddress("glGetQueryObjectui64vEXT");
        sOk = pGen && pBegin && pEnd && pGetI && pGetU64;
    }
    Prof::setGpuMode(sOk ? 1 : 2);
}

GLuint acquire() {
    if (!sFree.empty()) { GLuint q = sFree.back(); sFree.pop_back(); return q; }
    GLuint q = 0;
    pGen(1, &q);
    return q;
}

void flushGroup() {
    if (sGroupOpen) Prof::addGpuFrame(sGroupNs);
    sGroupOpen = false;
    for (auto& v : sGroupNs) v = 0;
}

void closeActive() {
    if (!sActiveQ) return;
    pEnd(kTimeElapsed);
    sPending.push_back({sActiveQ, sActiveSeg, sFrame});
    sActiveQ = 0;
    sActiveSeg = -1;
}

void poll() {
    while (!sPending.empty()) {
        const Pending p = sPending.front();
        GLint avail = 0;
        pGetI(p.q, kResultAvail, &avail);
        if (!avail) break;                                  // this one (and so the later ones) is not finished yet
        sPending.pop_front();
        GLint disjoint = 0;
        glGetIntegerv(kDisjoint, &disjoint);                // clears the flag: a clock change / power event makes the sample unusable
        unsigned long long ns = 0;
        if (!disjoint) pGetU64(p.q, kResult, &ns);
        sFree.push_back(p.q);
        if (disjoint) continue;
        if (sGroupOpen && p.frame != sGroupFrame) flushGroup();
        sGroupOpen = true;
        sGroupFrame = p.frame;
        sGroupNs[p.seg] += ns;
    }
    while (sPending.size() > 32) { sFree.push_back(sPending.front().q); sPending.pop_front(); }   // the readback fell far behind: drop the oldest
}

}  // namespace

void beginFrame() {
    if (!sInit) init();
    sFrame++;
    if (!Prof::enabled()) { if (sOk) closeActive(); return; }
    if (sOk) poll();
}

void segment(Prof::Gpu seg) {
    if (!sInit || !sOk || !Prof::enabled()) return;
    closeActive();
    sActiveQ = acquire();
    if (!sActiveQ) return;
    pBegin(kTimeElapsed, sActiveQ);
    sActiveSeg = (int)seg;
}

void endFrame() {
    if (!sInit || !Prof::enabled()) return;
    if (sOk) { closeActive(); return; }
    if ((sFrame & 7u) == 0u) {                              // fallback: how long is the GPU still busy once the CPU is done submitting
        const uint64_t t0 = Prof::nowNs();
        glFinish();
        Prof::addGpuFinishNs(Prof::nowNs() - t0);
    }
}

}  // namespace GpuProf
