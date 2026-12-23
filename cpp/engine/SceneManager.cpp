// =============================================================================
// engine/SceneManager.cpp - see SceneManager.h
// =============================================================================
#include "engine/SceneManager.h"
#include "engine/SimThread.h"
#include "engine/SimLock.h"
#include "foundation/MiniJson.h"
#include "io/FileSystem.h"
#include "world/World.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

#define TAG "SceneManager"
#include "foundation/Log.h"

namespace SceneManager {
namespace {

struct Req {
    int      op = 0;
    SceneDef def;
    Mode     mode = Mode::Single;
    bool     async = true;
    float    peak = 0.f;               // the highest fraction reported so far: progress never goes back
};
struct OpInfo { int id; float progress; bool done; };

std::mutex                gMx;                 // guards everything below that more than one thread reads
float                     gLoadFrac = 1.f;     // progress of the running load (0..1), for scripts
std::string               gLoadText;           // label of the running step
std::atomic<bool>         gFirstDone{false};
std::deque<Req>           gQueue;
std::vector<OpInfo>       gOps;                // the last kMaxOps operations
int                       gNextOp = 1;
std::string               gActive;
std::vector<std::string>  gLoaded;
std::atomic<bool>         gInFlight{false};
std::atomic<int>          gGeneration{0};
Hooks                     gHooks;

// GL-thread state of the load being run
bool                      gBusy = false;
Req                       gCur;
std::vector<Step>         gSteps;
size_t                    gIdx = 0;
bool                      gStepRan = false;

constexpr size_t kMaxOps = 64;

OpInfo* findOp(int id) {                       // gMx held by the caller
    for (OpInfo& o : gOps) if (o.id == id) return &o;
    return nullptr;
}

void setOp(int id, float progress, bool done) {
    std::lock_guard<std::mutex> lk(gMx);
    if (OpInfo* o = findOp(id)) { o->progress = progress; o->done = done; }
}

// Runs `job` on the simulation thread. The returned poll function posts it the first time it is called and then reports
// whether it has finished (the shape Step::poll wants).
std::function<bool()> simPoll(std::function<void()> job) {
    auto posted = std::make_shared<std::shared_ptr<std::atomic<bool>>>();
    return [posted, job]() -> bool {
        if (!*posted) *posted = SimThread::post(job);
        return (*posted)->load(std::memory_order_acquire);
    };
}

void reportProgress(float frac, const char* label);

std::vector<Step> buildSteps(const Req& r) {
    std::vector<Step> v;
    const SceneDef def  = r.def;
    const Mode     mode = r.mode;
    auto add = [&](const std::string& label, std::function<void()> fn, std::function<bool()> poll = nullptr, float frac = -1.f) {
        Step s; s.label = label; s.fn = std::move(fn); s.poll = std::move(poll); s.frac = frac;
        v.push_back(std::move(s));
    };

    bool somethingLoaded;
    { std::lock_guard<std::mutex> lk(gMx); somethingLoaded = !gLoaded.empty(); }

    // ── Single: stop the simulation, destroy the old scene's scripts (on the sim thread: the VM lives there), unload the world
    if (mode == Mode::Single) {
        if (somethingLoaded) {
            add("Leaving scene...", nullptr, simPoll([]{
                SimLock::Guard guard;
                if (gHooks.destroyScripts) gHooks.destroyScripts();   // OnDestroy of every script, then the components are dropped
            }), 0.03f);
            add("Unloading scene...", []{
                SimLock::Guard guard;
                if (gHooks.onUnload) gHooks.onUnload();
                TDWorld::unloadScene();
                std::lock_guard<std::mutex> lk(gMx);
                gLoaded.clear();
                gActive.clear();
            }, nullptr, 0.06f);
        }
    }

    // ── the scene file
    add("Loading " + def.name + "...", [def]{
        SimLock::Guard guard;
        TDWorld::setLoadPhase([](float f, const char* label) { reportProgress(f, label); });   // 0.10 read, 0.30 parsed, 0.65 assets prepared
        if (!TDWorld::loadScene(def.file.c_str())) LOGE("scene '%s': could not load '%s'", def.name.c_str(), def.file.c_str());
        TDWorld::setLoadPhase(nullptr);
    }, nullptr, 0.10f);

    // ── what only the app knows how to do for this scene (spawn the match, ...)
    if (gHooks.extraSteps) gHooks.extraSteps(def, mode, v);

    // ── the scene's XML canvases: on THIS (GL) thread, because inflating them creates fonts and textures (GL objects)
    add("Building UI...", []{
        SimLock::Guard guard;
        if (gHooks.buildUi) gHooks.buildUi();
    }, nullptr, 0.60f);

    // ── scripts
    add("Attaching scripts...", nullptr, simPoll([def, mode]{ if (gHooks.attachScripts) gHooks.attachScripts(def.name.c_str(), mode == Mode::Added); }), 0.65f);
    add("Starting scripts...", nullptr, simPoll([]{
        SimLock::Guard guard;                        // Awake/Start touch the world and the UI
        if (gHooks.startScripts) gHooks.startScripts();   // Awake (only scripts not yet awakened: Added scenes leave the others alone) then Start
    }), 0.75f);
    add("Optimizing scene...", []{
        SimLock::Guard guard;
        TDWorld::bakeBatch();                        // rebuilds the whole batch: safe to run again after an Added load
    }, nullptr, 0.85f);

    // ── done
    add("Ready", [def, mode]{
        {
            std::lock_guard<std::mutex> lk(gMx);
            if (mode == Mode::Single) { gLoaded.clear(); gActive = def.name; }
            gLoaded.push_back(def.name);
        }
        gGeneration.fetch_add(1);
        if (!def.screen.empty() && gHooks.showScreen) { SimLock::Guard guard; gHooks.showScreen(def.screen.c_str()); }
        SimThread::resetClock();                      // the simulation clock must not see the load as one long frame
        LOGW("scene '%s' ready (%s)", def.name.c_str(), mode == Mode::Single ? "Single" : "Added");
    }, nullptr, 0.90f);
    return v;
}

void reportProgress(float frac, const char* label) {
    if (frac < gCur.peak) frac = gCur.peak; else gCur.peak = frac;
    setOp(gCur.op, frac, false);
    std::lock_guard<std::mutex> lk(gMx);
    gLoadFrac = frac;
    gLoadText = label ? label : "";
}

// Runs the current step as far as it goes this frame. blocking = wait for sim-thread work instead of returning.
void runOne(bool blocking) {
    Step& s = gSteps[gIdx];
    const float frac = s.frac >= 0.f ? s.frac : (float)gIdx / (float)gSteps.size();
    if (!gStepRan) {
        gStepRan = true;
        LOGI("[%s %zu/%zu] %s", gCur.def.name.c_str(), gIdx + 1, gSteps.size(), s.label.c_str());
        reportProgress(frac, s.label.c_str());
        if (s.fn) s.fn();
    }
    if (s.poll) {
        if (blocking) { while (!s.poll()) std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
        else if (!s.poll()) return;               // still running on the simulation thread: try again next frame
    }
    gIdx++;
    gStepRan = false;
    if (gIdx >= gSteps.size()) {
        setOp(gCur.op, 1.f, true);
        gSteps.clear();
        gBusy = false;
        std::lock_guard<std::mutex> lk(gMx);
        gLoadFrac = 1.f; gLoadText.clear();
        gInFlight.store(!gQueue.empty());
        gFirstDone.store(true);
    }
}

} // namespace

// ── registry ──────────────────────────────────────────────────────────────────
void setHooks(const Hooks& h) { gHooks = h; }

// ── requests ──────────────────────────────────────────────────────────────────
int request(const SceneDef& def, Mode mode, bool async) {
    if (def.file.empty()) { LOGE("request: scene '%s' has no file", def.name.c_str()); return 0; }
    std::lock_guard<std::mutex> lk(gMx);
    Req r;
    r.op = gNextOp++;
    r.def = def;
    r.mode = mode;
    r.async = async;
    gQueue.push_back(r);
    gOps.push_back(OpInfo{r.op, 0.f, false});
    if (gOps.size() > kMaxOps) gOps.erase(gOps.begin());
    gInFlight.store(true);
    LOGW("request: scene '%s' (%s, %s) op=%d", def.name.c_str(), mode == Mode::Single ? "Single" : "Added", async ? "async" : "blocking", r.op);
    return r.op;
}

bool pump() {
    if (!gBusy) {
        {
            std::lock_guard<std::mutex> lk(gMx);
            if (gQueue.empty()) { gInFlight.store(false); return false; }
            gCur = gQueue.front();
            gQueue.pop_front();
        }
        gSteps = buildSteps(gCur);
        LOGW("pump: starting op %d (%s), %zu steps", gCur.op, gCur.def.name.c_str(), gSteps.size());   // diagnostic (LOGI is compiled out)
        gIdx = 0;
        gStepRan = false;
        gBusy = true;
    }
    if (!gCur.async) {                            // LoadScene: finish in this call
        while (gBusy) runOne(true);
    } else {
        runOne(false);
    }
    return true;
}

bool loading() { return gInFlight.load() || gBusy; }

float progress(int op) {
    std::lock_guard<std::mutex> lk(gMx);
    const OpInfo* o = findOp(op);
    return o ? (o->done ? 1.f : o->progress) : 1.f;
}

float loadProgress() { std::lock_guard<std::mutex> lk(gMx); return gLoadFrac; }
std::string loadLabel() { std::lock_guard<std::mutex> lk(gMx); return gLoadText; }
bool firstLoadFinished() { return gFirstDone.load(); }

bool isDone(int op) {
    std::lock_guard<std::mutex> lk(gMx);
    const OpInfo* o = findOp(op);
    return o ? o->done : true;
}

std::string activeScene() { std::lock_guard<std::mutex> lk(gMx); return gActive; }

bool isLoaded(const char* name) {
    if (!name) return false;
    std::lock_guard<std::mutex> lk(gMx);
    for (const std::string& s : gLoaded) if (s == name) return true;
    return false;
}

int generation() { return gGeneration.load(); }

} // namespace SceneManager
