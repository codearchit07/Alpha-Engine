// =============================================================================
// app/AndroidEntry.cpp  —  Android JNI entry-point
// =============================================================================
// Responsibilities (ONLY):
//   • Boot engine + UI
//   • Call loadScene("World_Scene.xml")   — all 3D objects defined there
//   • Auto-attach one script per node based on type flag (player/enemy/camera)
//   • Route touch/joystick input to the GScript player (PlayerMover.gs)
//   • Drive ScriptSystem each frame
//
// ZERO hard-coded object names, positions, or behaviour here.
// All of that lives in World_Scene.xml + its per-type script files.
//
// Behaviour is all G#: the scene files attach PlayerMover.gs / Camera.gs / Bullet.gs (<Script>) and Enemy.gs (role="ai") to every
// AI-controlled Character3D ("$ai").
// =============================================================================

#include "engine/Prefs.h"
#include "ui/AlphaUI.h"
#include "view/XmlInflater.h"   // XmlUI::loadTheme (boot step)
#include "render/FramePacing.h"   // frame fences + dynamic resolution
#include "render/RenderAPI.h"    // API_createTextureRGBA (the style files' vector textures)
#include "foundation/RuntimeState.h"
#include "ui/UISystem.h"
#include "engine/Timer.h"
#include "render/TextureCache.h"
// engine/ShaderCache.h is the existing engine shader manager (SHADERS global) — not included here
#include "render/ProgramCache.h"   // NEW: disk binary cache (renamed to avoid conflict)
#include "foundation/MemoryManager.h"   // NEW: Arena/Pool/Stack allocators
#include "loaders/AssetCache.h"      // NEW: Binary image + mesh disk cache
#include "world/World.h"
#include "Runtime/ScriptSystem.h"
#include "Runtime/ScriptCatalog.h"   // boot: precompiled game.gsrc, or compile assets/scripts/*.gs
#include "Runtime/SceneScripts.h"   // scripts declared in scene files
#include "view/Button.h"
#include "view/Switch.h"
#include "view/Checkbox.h"
#include "Runtime/SceneUi.h"        // <UI> canvases (XML UI)
#include "input/Input.h"      // keyboard + multi-touch + gestures (fed below, read by Runtime/InputBindings.cpp)
#include <time.h>

// The app's external data directory (caches, and where a freshly compiled scripts/game.gsrc is written for shipping).
static const char* kDeviceBase = "/storage/emulated/0/Android/data/com.alpha.naty";

#include "scripts/PlayerCommon.h"
#include "foundation/EngineSettings.h"
#include "foundation/MiniToml.h"
#include "Runtime/ScriptBridge.h"     // GScript VM bridge — see ScriptBridge.h
#include "Runtime/ScriptCatalog.h"   // boot: precompiled game.gsrc, or compile assets/scripts/*.gs
#include "Runtime/ScriptBindings.h"   // built-in script API + input feed
#include "engine/SimThread.h"        // the VM + the engine's logic run on their own thread; the GL thread only renders
#include "engine/SimLock.h"          // the lock between the two
#include "engine/SceneManager.h"      // scenes: Single / Added, async loading with progress
#include "world/World.h"               // Character3D/StaticBody3D facades — see migration note there
#include <sys/stat.h>   // mkdir
#include <atomic>
#include <cstring>
#include "io/FileSystem.h"
#include "animation/AnimationData.h"   // rigs / clips / states (assets/Rigs/<Name>.toml)
#include "Audio/OggDecoder.h"       // .ogg temp-dir setup

#include "compat/CompatRenderer.h"
#include "compat/GLGuard.h"
#include "compat/SafeShaderCache.h"


static void installSceneHooks();            // defined below, next to gSimTicking

#undef  TAG
#define TAG "MAIN"

#include "engine/CrashLog.h"
#include "render/PostFX.h"
#include "render/GpuProfiler.h"      // GPU time per frame for the profiler box
#include "foundation/Profiler.h"       // the profiler box: CPU / draw / texture / memory counters
#include "Audio/Audio.h"
#include "foundation/Log.h"
#ifdef ALPHA_GFX_DEMO
#include "app/GfxDemo.h"          // visual demo of the new graphics module (GFXDEMO=1 ./buildA7.sh); not part of a normal build
#endif
__attribute__((constructor))
static void native_preinit() {
    __android_log_print(ANDROID_LOG_ERROR,
                        "NATIVE_TEST",
                        "libmain.so loaded successfully");
}

// =============================================================================
// App globals
// =============================================================================
JavaVM*        gJVM      = nullptr;
jobject        gActivity = nullptr;
AAssetManager* gAssetMgr = nullptr;
float          gFps      = 0.f;


enum class AppState { STOPPED, RUNNING, PAUSED };
static std::atomic<AppState> gAppState{AppState::STOPPED};   // read by the simulation thread, written by the GL thread
static bool     gInitialized = false;

// Set true when the boot sequence has finished: the first scene is loaded (or failed to load). The Java-side splash screen covers
// the window until then (the engine draws no loading UI of its own); see buildLoadSteps()/runLoadStep() below.
// std::atomic because it's read from the UI thread (splash poll) and written from the GL thread.
static std::atomic<bool> gEngineCoreReady{false};

static auto  sLastTime = std::chrono::steady_clock::now();
static float getDt() {
    auto  now = std::chrono::steady_clock::now();
    float dt  = std::chrono::duration<float>(now - sLastTime).count();
    sLastTime = now;
    // FIX: this used to return a FIXED 0.016 s for any frame slower than
    // 100 ms (and Qua_render then capped everything else at 50 ms), so on a
    // slow frame the game clock advanced far less than real time passed —
    // animation speed became proportional to frame rate. Return the true
    // wall-clock delta; only reject non-positive values and cap at 0.25 s so a
    // pause/resume doesn't produce one giant jump.
    if (!(dt > 0.f)) return 0.016f;
    return dt < 0.25f ? dt : 0.25f;
}
static float sFpsAccum = 0.f; static int sFpsFrames = 0;
static void  trackFPS(float dt) {
    sFpsAccum += dt; sFpsFrames++;
    if (sFpsAccum >= 1.f) {
        gFps = (float)sFpsFrames / sFpsAccum;
        sFpsAccum = 0.f; sFpsFrames = 0;
    }
}

// Fast-access script pointers for input routing (also used by the queued
// load steps below, so declared here ahead of them).
// Non-static getter — avoids extern on a static which causes UnsatisfiedLinkError

// =============================================================================
// Boot: the engine's own start-up work, one small named step per rendered frame (the splash screen is on top meanwhile).
// fn  : runs once, on the GL thread (anything that creates GL objects).
// poll: optional; called every frame after fn until it returns true - used for work that runs on the simulation thread,
//       so the frames keep being drawn while the scripts compile.
struct LoadStep { const char* label; std::function<void()> fn; std::function<bool()> poll; };
static std::vector<LoadStep> gLoadSteps;
static size_t                gLoadStepIndex = 0;
static bool                  gLoadFinished  = false;

// Populates gLoadSteps. Cheap — just builds a list of closures; none of them
// run until runLoadStep() pops them one at a time.
static void buildLoadSteps() {
    gLoadSteps.clear();
    gLoadStepIndex = 0;
    gLoadFinished  = false;

    gLoadSteps.push_back({"Reading configuration...", []{
        // Must run before anything else touches a file — every FileSystem call
        // below (and inside EngineSettings_load) fails closed until
        // this succeeds.
        FileSystem::init(gAssetMgr);
        // (The GScript VM is NOT created here: it lives on the simulation thread. ScriptCatalog::Compile(), run by the
        //  "Compiling scripts..." step on that thread, initialises it.)
        // Load engine_config.toml BEFORE TDWorld::init(): API_init() (called from it)
        // creates the shadow-map textures/FBOs and needs shadow.resolution /
        // farResolution at that moment.
        EngineSettings_load("res://engine_config.toml");
        UI::setReference(gSettings.ui.refW, gSettings.ui.refH);
        UI::setScaleMode(gSettings.ui.scaleMode == 1 ? DP::ScaleMode::Width
                       : gSettings.ui.scaleMode == 2 ? DP::ScaleMode::Height : DP::ScaleMode::Fit);
        UI::ScaleToScreen(gSettings.ui.scaleToScreen);
    }});

    gLoadSteps.push_back({"Starting engine core...", []{
        TDWorld::init(gAssetMgr);
    }});

    gLoadSteps.push_back({"Loading UI theme...", []{               // the @color / @dimen tokens of every XML canvas
        std::string xml, err;
        if (!FileSystem::assetRead("ui/theme.xml", xml)) { LOGE("UI: ui/theme.xml is missing from the assets"); return; }
        if (!XmlUI::loadTheme(xml.data(), xml.size(), err)) LOGE("UI: ui/theme.xml: %s", err.c_str());
        // alpha:style="name.xml" on any view: the style files of assets/Styles (colours, gradient, a vector picture rasterised to a texture)
        XmlUI::StyleLoaders styles;
        styles.readText = [](const std::string& path, std::string& text) { return FileSystem::assetRead(path.c_str(), text); };
        styles.makeTexture = [](const unsigned char* rgba, int w, int h) -> unsigned int { return API_createTextureRGBA(rgba, w, h); };
        XmlUI::setStyleLoaders(styles);
    }});
    gLoadSteps.push_back({"Loading audio...", []{
    }});

    gLoadSteps.push_back({"Loading animations...", []{
        AnimData::load("Rigs");
    }});

    // The VM and all script work run on the SIMULATION thread (engine/SimThread). This step hands the compile over and
    // keeps rendering until it reports back. Every script is compiled ONCE, here; each scene then only
    // attaches (the scene files' <Script> elements, run by SceneManager).
    gLoadSteps.push_back({"Compiling scripts...", nullptr, []() -> bool {
        static std::shared_ptr<std::atomic<bool>> job;
        if (!job) job = SimThread::post([] { ScriptCatalog::Compile(kDeviceBase); });
        if (!job->load(std::memory_order_acquire)) return false;
        job.reset();
        return true;
    }});

    gLoadSteps.push_back({"Preparing scenes...", []{
        installSceneHooks();
    }});

    // The main scene is the ENGINE's to start: engine_config.toml [Main] Scene names it, assets/Scenes/<Scene>.toml says where it
    // lives (File) and SceneManager then loads the file, the scripts, the batch and the scene's own UI canvases.
    gLoadSteps.push_back({"Starting...", []{
        std::string scene = "Lobby";
        { char* buf = nullptr; int sz = 0;
          if (FileSystem::readFile("res://engine_config.toml", &buf, &sz)) {
              mtoml::Result r;
              if (mtoml::parse(std::string(buf, (size_t)sz), r, false)) {
                  if (const mj::Value* m = r.root.get("Main")) scene = mj::getStr(m, "Scene", scene.c_str());
              } else LOGE("engine_config.toml: %s", r.err.c_str());
              FileSystem::freeBuffer(buf);
          } else LOGE("engine_config.toml not found: starting '%s'", scene.c_str()); }
        SceneManager::SceneDef d; d.name = scene;
        { char* buf = nullptr; int sz = 0; const std::string path = "res://Scenes/" + scene + ".toml";
          if (FileSystem::readFile(path.c_str(), &buf, &sz)) {
              mtoml::Result r;
              if (mtoml::parse(std::string(buf, (size_t)sz), r)) { d.file = mj::getStr(&r.root, "File", ""); }
              else LOGE("%s: %s", path.c_str(), r.err.c_str());
              FileSystem::freeBuffer(buf);
          } else LOGE("main scene '%s': %s not found (is assets/Scenes packaged in the APK?)", scene.c_str(), path.c_str()); }
        if (!SceneManager::request(d, SceneManager::Mode::Single, true)) LOGE("main scene '%s' could not be started", scene.c_str());
    }, []() -> bool {
        return !SceneManager::pump();          // drive the scene load until it has finished
    }});
}

// Runs exactly one queued step per call. Cheap to call every frame — it just
// checks the index, so callers can call it unconditionally once loading has
// started.
static void runLoadStep() {
    if (gLoadStepIndex >= gLoadSteps.size()) { gLoadFinished = true; return; }
    const LoadStep& step = gLoadSteps[gLoadStepIndex];
    static size_t sLoggedStep = (size_t)-1;
    if (sLoggedStep != gLoadStepIndex) {
        sLoggedStep = gLoadStepIndex;
        LOGI("[Load %zu/%zu] %s", gLoadStepIndex + 1, gLoadSteps.size(), step.label);
        CrashLog::Set2("load step", step.label);
        if (step.fn) step.fn();
    }
    if (step.poll && !step.poll()) return;      // still running on the simulation thread: try again next frame
    gLoadStepIndex++;
    if (gLoadStepIndex >= gLoadSteps.size()) {
        gLoadFinished = true;
        gEngineCoreReady.store(true, std::memory_order_release);        // the first scene is ready: the splash screen may go
        LOGW("boot finished");
    }
}

static constexpr float kFixed = TDWorld::FIXED_TIMESTEP;
static float sFixed = 0.f;


// =============================================================================
// Fixed-step, update, late-update, render
// =============================================================================
// What the physics raised -> the receiving node's scripts (OnCollisionEnter(CollisionInfo) ...)
static void onContactEvent(TDWorld::ContactEventKind k, Node3D* receiver, const TDWorld::CollisionInfo& info) {
    using K = TDWorld::ContactEventKind;
    switch (k) {
    case K::CollisionEnter: ScriptSystem::FireCollisionEnter(receiver, info); break;
    case K::CollisionStay:  ScriptSystem::FireCollisionStay (receiver, info); break;
    case K::CollisionExit:  ScriptSystem::FireCollisionExit (receiver, info); break;
    case K::TriggerEnter:   ScriptSystem::FireTriggerEnter  (receiver, info); break;
    case K::TriggerStay:    ScriptSystem::FireTriggerStay   (receiver, info); break;
    case K::TriggerExit:    ScriptSystem::FireTriggerExit   (receiver, info); break;
    }
}
// One fixed step: the scripts move things (OnMove, then FixedUpdate), then the engine simulates what they moved.
static void onFixedUpdate(float dt) {
    TDWorld::setContactCallback(&onContactEvent);
    TDWorld::gScriptDt = dt;         // MoveAndSlide scales by this
    {
        PROF_SCOPE(Prof::CpuScripts);
        ScriptSystem::Move(dt);          // OnMove(): where a script calls MoveAndSlide
        ScriptSystem::FixedUpdate(dt);   // PlayerMover.gs, Bullet.gs, Enemy.gs ...
    }
    {
        PROF_SCOPE(Prof::CpuPhysics);
        TDWorld::fixedUpdate();          // rigidbodies, collider sync, collision / trigger events
    }
}
// MotionEvent / KeyEvent times are SystemClock.uptimeMillis() = CLOCK_MONOTONIC in ms: the input system must be ticked on the same clock.
static double monoMs() { timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6; }
static void onUpdate(float dt) {
    AlphaInput::System::get().update(monoMs());   // time-based gestures (long press) fire before the scripts poll
    SceneUi::enqueue();                           // <UI> nodes of a prefab a script just instantiated
    if (SceneScripts::hasPending()) {             // scripts of a prefab a script just instantiated: attached here, never inside a script call
        SceneScripts::attachPending();
        ScriptSystem::AwakeAll(); ScriptSystem::StartAll();
    }
    TIMERS.update(dt);
    ANIM.update(dt);
    // (no TDWorld::update(dt) here any more: it ran a SECOND fixed-step loop with its own accumulator, which stepped the
    //  rigidbodies twice per step and gave the renderer an alpha out of phase with the commits)
    TOAST.update(dt);
    TDWorld::gScriptDt = dt;        // MoveAndSlide called from Update scales by the frame time
    {
        PROF_SCOPE(Prof::CpuScripts);
        ScriptBridge::Pump(dt);         // G# tasks: await continuations / timers / worker results + coroutines, on THIS (the script) thread
        ScriptSystem::Update(dt);
    }
    MARK_DIRTY;
}
static void onLateUpdate(float dt) {
    TDWorld::gScriptDt = dt;
    { PROF_SCOPE(Prof::CpuScripts); ScriptSystem::LateUpdate(dt); }   // Camera.gs (via ScriptComponent): FOV lerp + shake
    AlphaInput::System::get().endFrame();   // "pressed / began / tapped this frame" are valid until here
}

static void resetForUI() {
    glViewport(0,0,(int)gScreenW,(int)gScreenH);
    glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(0);
    glBindBuffer(GL_ARRAY_BUFFER,0); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,0);
}
static void onRenderBody() {
    // FIX (Adreno: 3D missing in rectangular tiles / stale-depth artifacts):
    // resetForUI() below ends every frame with glDepthMask(GL_FALSE). glClear's
    // depth (and colour) write is MASKED by glDepthMask/glColorMask per the GLES
    // spec, so from the 2nd frame on this clear did NOT clear depth on
    // spec-conforming drivers (Adreno) and last frame's depth stayed in the
    // buffer, rejecting fresh 3D fragments. Mali happens to clear anyway, which
    // is why the Poco looked fine. (core/UIRenderer.cpp::beginFrame documents the same
    // rule but is not the function that runs.) Frame 1 always works because
    // the default mask is TRUE — matching the GL_Dump, which only samples frame 1.
    TDWorld::flushPendingGLWork();   // GL objects a script asked for (Mesh3D.LoadMesh) are created here, not on the sim thread
    SceneUi::pump();                 // XML canvases of <UI> nodes: fonts / textures need this thread
    glDepthMask(GL_TRUE);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glDisable(GL_SCISSOR_TEST);
    // Post effects: the 3D scene is drawn into an offscreen target, then bloom/vignette/etc. composite it to the
    // screen. UI is drawn afterwards, straight to the screen, so it is never bloomed. (No-op if disabled/unsupported.)
    { PROF_SCOPE(Prof::CpuPost); PostFX::Begin((int)gScreenW, (int)gScreenH); }
    Prof::addFillPixels(Prof::Pass::Scene, (long long)gScreenW * (long long)gScreenH);   // the scene target is written once per frame
    glClearColor(0.10f,0.15f,0.25f,1.f);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    TDWorld::render();   // draws at lerp(prevState, curState, alpha)
    Prof::setPass(Prof::Pass::Post);
    GpuProf::segment(Prof::GpuPost);
    { PROF_SCOPE(Prof::CpuPost); PostFX::End(); }
    resetForUI();
    Prof::setPass(Prof::Pass::Ui);
    GpuProf::segment(Prof::GpuUi);
    { PROF_SCOPE(Prof::CpuUi); gBatch.begin(); SCREENS.draw(); SceneUi::drawWorld(); TOAST.draw(); gBatch.flush(); }
}
// One rendered frame: the profiler counters roll over here, and the CPU time of the body is the box's "CPU submit". The GPU timing
// (timer queries / the glFinish sample) brackets the body but is NOT part of that CPU time.
static void onRender() {
    Prof::beginFrame();
    GpuProf::beginFrame();
    GpuProf::segment(Prof::GpuScene);
    { PROF_SCOPE(Prof::CpuRender); onRenderBody(); }
    GpuProf::endFrame();
}

static void onPause() {
    SimLock::Guard guard;
    if (gAppState!=AppState::RUNNING) { LOGI("lifecycle: pause ignored (state=%d: engine not running)", (int)gAppState.load()); return; }
    // Suspend only: the scene, UI tree, script instances and gameplay state stay in memory; simTick() and render() stand
    // still while the state is PAUSED.
    gAppState=AppState::PAUSED; TOUCH.cancelAll();
    AUDIO.pauseAll();
    Prefs::flush();
    LOGI("lifecycle: PAUSED (state kept: nodes=%d)", TDWorld::getNodeCount());
}
static void onResume() {
    SimLock::Guard guard;
    if (gAppState!=AppState::PAUSED) { LOGI("lifecycle: resume ignored (state=%d: nothing was paused)", (int)gAppState.load()); return; }
    gAppState=AppState::RUNNING;
    AUDIO.resumeAll();
    sLastTime=std::chrono::steady_clock::now();
    TDWorld::GetFixedUpdateAccumulator().Reset();
    sFixed = 0.f;
    SimThread::resetClock();
    MARK_DIRTY;
    LOGI("lifecycle: RESUMED the existing engine (no init, no scene load, no UI rebuild)");
}
// static void onDestroy() {
    // ScriptSystem::DestroyAll(); TDWorld::destroy();
    // TEXTURES.destroyAll(); // ProgramCache_destroy() called below handles shader cleanup
    // // NEW: Destroy cache systems (flushes stats to logcat before freeing)
    // ProgramCache_destroy();
    // AssetCache_destroy();
    // MemoryManager_destroy();
    // if (gActivity) {
        // JNIEnv* env=nullptr;
        // if (gJVM&&gJVM->GetEnv((void**)&env,JNI_VERSION_1_6)==JNI_OK)
            // env->DeleteGlobalRef(gActivity);
        // gActivity=nullptr;
    // }
    // gPlayerScript=nullptr; gCameraScript=nullptr;
    // gAppState=AppState::STOPPED;
// }

static void onDestroy() {
    // Before TDWorld::destroy(): ScriptComponent::OnDestroy() (fired by
    // DestroyAll(), same as every other NodeScript) still calls into the VM
    // for each attached .gs script's onDestroy(), so the VM must still be
    // alive at that point. ScriptBridge::Shutdown() itself comes after, once
    // nothing will call into it again.
    // Script callbacks (OnDestroy) and the VM shutdown run on the simulation thread, where the VM lives. Then that thread
    // is joined and the GL objects (meshes, textures) are freed here, on the GL thread, which owns them.
    SimThread::runAndWait([] {
        SimLock::Guard guard;
        ScriptSystem::DestroyAll(true);
        ScriptBridge::Shutdown();
    });
    SimThread::stop();
    TDWorld::destroy();
    TEXTURES.destroyAll();
    CompatRenderer::shutdown();   // replaces ProgramCache_destroy()
    AssetCache_destroy();
    MemoryManager_destroy();
    if (gActivity) {
        JNIEnv* env = nullptr;
        if (gJVM && gJVM->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_OK)
            env->DeleteGlobalRef(gActivity);
        gActivity = nullptr;
    }
    AUDIO.destroy();
    gAppState = AppState::STOPPED;
}

// One simulation step. Runs on the SIMULATION thread (engine/SimThread), with SimLock held, at SimThread::kSimHz. This is
// where every script callback, the physics and the timers run; the GL thread never executes any of it.
float gSimDt = 1.f / SimThread::kSimHz;   // real time of the current step (Time.DeltaTime in scripts)
static void simTick(float dt) {
    if (gAppState!=AppState::RUNNING) return;
    PROF_SCOPE(Prof::CpuSimTick);
    Prof::noteSimTick();
    gSimDt = dt;
    // A scene is loading (the world is half built): the game does not step, only persistent scripts (the loading screen) update.
    if (SceneManager::loading()) { ScriptSystem::UpdatePersistent(dt); MARK_DIRTY; return; }
    sFixed+=dt;
    int steps = 0;
    while (sFixed>=kFixed && steps < TDWorld::MAX_FIXED_STEPS) { onFixedUpdate(kFixed); sFixed-=kFixed; steps++; }
    if (sFixed >= kFixed) sFixed = 0.f;                       // fell too far behind: drop the rest instead of spiralling
    // THE one fixed-step clock: the renderer interpolates with the time left in THIS accumulator.
    TDWorld::GetFixedUpdateAccumulator().Sync(sFixed);
    onUpdate(dt); onLateUpdate(dt);
}
static bool gSimTicking = false;   // GL thread only: the simulation steps start once loading has finished

// What SceneManager needs from the app: the scene-specific loading steps and the script hooks. A scene's screens are its own <Canvas> nodes (SceneUi).
static void installSceneHooks() {
    SceneManager::Hooks h;
    h.onUnload     = []{ SceneUi::unloadAll(); };   // the scene's UI canvases die with the scene
    h.extraSteps   = [](const SceneManager::SceneDef&, SceneManager::Mode, std::vector<SceneManager::Step>& steps) {
        auto add = [&](const char* label, std::function<void()> fn) {
            SceneManager::Step st; st.label = label; st.fn = std::move(fn); steps.push_back(std::move(st));
        };
        add("Releasing load memory...", []{ MemoryManager_endLoad(); });   // 8MB load-arena staging buffers
    };
    h.destroyScripts = []{ ScriptSystem::DestroyAll(); ScriptBindings::ClearNodeParams(); };
    h.buildUi        = []{ SceneUi::enqueue(); SceneUi::pump(); };
    h.attachScripts  = [](const char* scene, bool additive){
        // The scene file decides which script runs on which node. Its <Canvas>/<UI> XML is inflated BEFORE the scripts attach, so a script
        // finds its views (GetComponent<T>) already in Awake.
        { SimLock::Guard guard; SceneScripts::attachPending(); SceneUi::enqueue(); }   // the canvases were built by the "Building UI" step (GL thread)
        (void)scene; (void)additive;
    };
    h.startScripts   = []{ ScriptSystem::AwakeAll(); ScriptSystem::StartAll(); };
    SceneManager::setHooks(h);
}

// =============================================================================
// Touch / camera-swipe dispatch
// =============================================================================
static constexpr int kMaxP=10;
static View* gOwner[kMaxP]={};
static float gPrevX[kMaxP]={}, gPrevY[kMaxP]={};
static bool  gSwipe[kMaxP]={};
// gRightDown: true when the DOWN for this pointer landed on the right half.
// Used so MOVE always rotates camera on the right half, even when a button
// (shoot, aim) consumed the DOWN event — that is standard mobile TPS behaviour.
static bool  gRightDown[kMaxP]={};

static void dispatchPointer(int id,float x,float y,int action) {
    int s=(id>=0&&id<kMaxP)?id:-1;
    switch(action) {
    case 0: {
        if (EditText::gActiveEditText && !EditText::gActiveEditText->contains(x, y)) {
            EditText::gActiveEditText->blur();
        }
        TOUCH._lastConsumer=nullptr; if(!SceneUi::onTouch(x,y)) SCREENS.onTouch(x,y); UI.onTouch(x,y);
        if(s>=0){
            View* c=TOUCH._lastConsumer;
            // A widget is "real" (it owns the finger, the release goes to it) when it can react: a Button / Switch / Checkbox / EditText ALWAYS
            // can, even with no onClick and no background fill. Scripts poll their clicks (ConsumeClick), so without this the release of a tap on
            // the right half of the screen was treated as a camera swipe and never delivered: the button pressed but never "clicked".
            bool real=c&&(c->onClick||c->draggable||c->wantsMove||
                          c->bgColor.a>0.01f||c->onTouchDown||c->onTouchUp_cb||
                          dynamic_cast<Button*>(c)||dynamic_cast<Switch*>(c)||dynamic_cast<Checkbox*>(c)||dynamic_cast<EditText*>(c));
            gOwner[s]=real?c:nullptr;
            // Touch pass-through (View::GhostTouch): if a real UI view took
            // this touch it is consumed by the UI and must NOT also rotate the
            // camera — unless that view opted in (only the fire button does, so
            // you can drag to aim while firing). Before this, ANY widget on the
            // right half (the settings panel, scroll views, Jump, weapon slots...)
            // let the finger's drag leak through and spin the camera.
            const bool onRight   = x > gScreenW*0.5f;
            const bool uiBlocks  = real && !c->ghostTouch;
            gSwipe[s]     = (!real && onRight);
            gRightDown[s] = onRight && !uiBlocks;
            if(gSwipe[s]||gRightDown[s]){gPrevX[s]=x;gPrevY[s]=y;}
        }
        break;
    }
    case 1: {
        if(s>=0){
            if(gOwner[s]){gOwner[s]->onTouchUp(x,y);gOwner[s]=nullptr;}
            else if(!gSwipe[s]){SceneUi::onTouchUp(x,y);SCREENS.onTouchUp(x,y);UI.onTouchUp(x,y);}
            gSwipe[s]=false; gRightDown[s]=false;
        }
        break;
    }
    case 2: {
        if(s>=0){
            if(gOwner[s]) gOwner[s]->onTouchMove(x,y);
            // Rotate camera whenever this pointer started on the right half,
            // regardless of whether a button also owns it.
            if(gRightDown[s]){
                gLookDX += (x-gPrevX[s]); gLookDY += (y-gPrevY[s]);   // recorded only: Camera.gs reads it via Input.Axis
                gPrevX[s]=x; gPrevY[s]=y; MARK_DIRTY;
            }
        }
        break;
    }
    }
}

void showAndroidKeyboard() {
    JNIEnv* env = nullptr;
    gJVM->AttachCurrentThread((void**)&env, nullptr);
    jclass cls =
        env->GetObjectClass(gActivity);
    jmethodID mid =
        env->GetMethodID(
            cls,
            "showKeyboard",
            "()V"
        );
    env->CallVoidMethod(gActivity, mid);
}

void hideAndroidKeyboard() {
    JNIEnv* env = nullptr;
    gJVM->AttachCurrentThread((void**)&env, nullptr);
    jclass cls =
        env->GetObjectClass(gActivity);
    jmethodID mid =
        env->GetMethodID(
            cls,
            "hideKeyboard",
            "()V"
        );
    env->CallVoidMethod(gActivity, mid);
}

// (no native UI: the screens are XML canvases of their scenes, behaviour is G#)

// =============================================================================
// JNI
// =============================================================================
extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm,void*){gJVM=vm;return JNI_VERSION_1_6;}

extern "C" JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_setDensity(JNIEnv*,jobject,jfloat d){DP::density=d; AlphaInput::System::get().configure(d);}

// extern "C" JNIEXPORT void JNICALL
// Java_com_alpha_naty_Qua_init(JNIEnv* env,jobject,jobject am,jobject act,jfloat d){
    // DP::density=d; gActivity=env->NewGlobalRef(act);
    // gAssetMgr=AAssetManager_fromJava(env,am); initRenderer();

    // // ── NEW: Boot memory, shader and asset cache systems ─────────────────────
    // // basePath must be the app's external data directory.
    // // On Android 10+ use getExternalFilesDir() from Java and pass via JNI;
    // // here we use the known package path as a safe default.
    // static const char* kBasePath =
        // "/storage/emulated/0/Android/data/com.alpha.naty";
    // MemoryManager_init();                 // Arena/Pool allocators
    // ProgramCache_init(kBasePath);          // GL binary cache → .../cache/ShaderCache/
    // AssetCache_init(kBasePath);           // Mesh/image cache → .../files/Models|Image/

    // AAsset* fa=AAssetManager_open(gAssetMgr,"font.ttf",AASSET_MODE_STREAMING);
    // if(!fa){LOGE("font.ttf missing");}else{
        // size_t sz=AAsset_getLength(fa); unsigned char* fb=new unsigned char[sz];
        // AAsset_read(fa,fb,sz); AAsset_close(fa);
        // FONTS.loadData(fb,sz); delete[] fb;
        // FONTS.small();FONTS.body();FONTS.medium();FONTS.large();FONTS.title();
    // }
    // gAppState=AppState::STOPPED; sLastTime=std::chrono::steady_clock::now();
    // LOGI("init done");
// }

extern "C" JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_init(JNIEnv* env, jobject obj,
                              jobject am, jobject act, jfloat d) {
    // One-time engine initialisation. A NEW Activity in the same process (config change, or the old one was destroyed by
    // the OS while the process lives on) calls this again: the engine, scene, UI and scripts are still in memory, so only
    // the Activity-bound handles are replaced and the GPU side is rebuilt by Qua_reinit().
    static bool sCoreInitialised = false;
    if (sCoreInitialised) {
        LOGI("lifecycle: init() again in a live process: re-attaching to the new Activity (no re-initialisation)");
        DP::density = d;
        if (gActivity) env->DeleteGlobalRef(gActivity);
        gActivity = env->NewGlobalRef(act);
        gAssetMgr = AAssetManager_fromJava(env, am);
        FileSystem::init(gAssetMgr);
        return;
    }
    LOGI("lifecycle: init() first-time engine initialisation");
    CrashLog::Install();   // a native crash now logs signal + 'what was running' + a backtrace to logcat (tag CrashLog)
    DP::density = d;
    gActivity   = env->NewGlobalRef(act);
    gAssetMgr   = AAssetManager_fromJava(env, am);

    // FIX (no text anywhere): FileSystem::init() used to run only in onStart(),
    // which fires from Qua_render — AFTER this function. The font.ttf load
    // below goes through FileSystem::openAsset(), which fails closed until
    // init() has run, so FONTS never got any font data and every getFont()
    // returned nullptr (=> no text). Init here, before anything uses it
    // (CompatRenderer::boot / SafeShaderCache also include FileSystem).
    // onStart() still calls init() again; that is harmless (manifest re-parse).
    if (!FileSystem::init(gAssetMgr)) LOGE("FileSystem::init failed in Qua_init");

    static const char* kBasePath =
        "/storage/emulated/0/Android/data/com.alpha.naty";
    Log_init(kBasePath);   // files/logs/engine.log, write mode (LOGW/LOGE only)

    // ── Memory manager first (no GL dependency) ───────────────────────────
    MemoryManager_init();

    // ── Safe renderer boot (replaces raw initRenderer()) ─────────────────
    // This runs: EGL validation → GPU probe → tier select → shader cache init
    // → watchdog start.  On failure it shows a dialog and returns ok=false.
    CompatRenderer::BootResult boot =
        CompatRenderer::boot(env, gActivity, gAssetMgr, 0, 0, kBasePath);

    if (!boot.ok) {
        // Dialog already shown by CompatRenderer::boot().
        // Do NOT proceed — flag engine as stopped.
        gAppState = AppState::STOPPED;
        LOGE("Engine boot FAILED — environment unsupported");
        return;
    }
    
    initRenderer();
    AUDIO.init(gAssetMgr);   // must come after initRenderer(); needed before any load/play calls
    const char* tierStr[] = {"TIER_0 (Safe)", "TIER_1 (Reduced)", "TIER_2 (Full)"};
    LOGI("Renderer tier: %s", tierStr[(int)boot.tier]);

    // ── Existing init code continues normally ─────────────────────────────
    // (font loading, asset cache, etc. — unchanged)

    MemoryManager_init();                 // Arena/Pool allocators
    ProgramCache_init(kBasePath);          // GL binary cache → .../cache/ShaderCache/
    {   // .ogg decode needs one small writable temp file (see Audio/OggDecoder.h).
        // ProgramCache_init() just above already created "<kBasePath>/cache/", so
        // only the one leaf directory needs making here.
        char oggTmp[512]; snprintf(oggTmp, sizeof(oggTmp), "%s/cache/AudioTmp", kBasePath);
        mkdir(oggTmp, 0777);
        OggDecoder::setTempDir(oggTmp);
    }
    AssetCache_init(kBasePath);           // Mesh/image cache → .../files/Models|Image/

    // Alpha Unit defaults: a 1020 x 700 canvas scaled to the screen. (engine_config.toml "ui" can
    // override this in onStart(); a later change rebuilds the UI at the new scale.)
    UI::setReference(1020.f, 700.f);
    UI::ScaleToScreen(true);
    UI::onScaleChanged = []() { SCREENS.screenW = TOAST.screenW = gScreenW; SCREENS.screenH = TOAST.screenH = gScreenH; SceneUi::onResize(gScreenW, gScreenH); MARK_DIRTY; };   // re-layout only (scripts hold the views)

    AAsset* fa = FileSystem::openAsset("res://font.ttf");   // mapped in manifest.json
    if (!fa) { LOGE("font.ttf missing"); }
    else {
        size_t sz = AAsset_getLength(fa);
        unsigned char* fb = new unsigned char[sz];
        AAsset_read(fa, fb, sz); AAsset_close(fa);
        FONTS.loadData(fb, sz); delete[] fb;
        FONTS.small(); FONTS.body(); FONTS.medium(); FONTS.large(); FONTS.title();
    }

    AssetCache_init(kBasePath);
    gAppState = AppState::STOPPED;
    sLastTime = std::chrono::steady_clock::now();
    {   // small persisted values (selected weapon ...): survive the process being killed and restarted
        char dir[512], pf[512];
        snprintf(dir, sizeof(dir), "%s/files", kBasePath); mkdir(dir, 0777);
        snprintf(pf, sizeof(pf), "%s/files/prefs.txt", kBasePath);
        Prefs::init(pf);
    }
    sCoreInitialised = true;
    LOGI("init done");
}

// Polled by MainActivity's splash-screen overlay: min-time-on-screen AND this being true (the first scene is loaded)
// is what lets the splash dismiss (see MainActivity.java).
extern "C" JNIEXPORT jboolean JNICALL
Java_com_alpha_naty_Qua_isCoreReady(JNIEnv*, jobject) {
    return gEngineCoreReady.load(std::memory_order_acquire) ? JNI_TRUE : JNI_FALSE;
}

// extern "C" JNIEXPORT void JNICALL
// Java_com_alpha_naty_Qua_reinit(JNIEnv*,jobject){
    // initRenderer(); FONTS.reloadAllTextures(); TEXTURES.reuploadAll();
    // // Context loss invalidates in-memory GL handles only — disk cache is intact.
    // // reloadAfterContextLoss() clears the handle table so next draw call
    // // loads binaries from disk instead of recompiling from GLSL source.
    // ProgramCache_reloadAfterContextLoss();
// }

extern "C" JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_reinit(JNIEnv* env, jobject) {
    // A (new) GL context is current: the first one at startup, or a recreated one (the OS dropped the old context, or a new
    // Activity brought a new surface). Only GPU objects are rebuilt here; logical state is never touched.
    static int sContextGen = 0;
    sContextGen++;
    LOGI("lifecycle: GL context #%d created (%s)", sContextGen, sContextGen == 1 ? "first context" : "RECREATED: restoring GPU resources");
    CompatRenderer::BootResult r = CompatRenderer::reboot(env, gActivity);
    if (!r.ok) {
        LOGE("reinit: reboot failed — %s", r.failReason.c_str());
        return;
    }
    initRenderer();
    AUDIO.init(gAssetMgr);
    FONTS.reloadAllTextures();
    PostFX::OnContextLost();   // its FBOs/shaders died with the context; Begin() rebuilds them
    FramePacing::onContextLost();
    TEXTURES.reuploadAll();
    ProgramCache_reloadAfterContextLoss();
#ifdef ALPHA_GFX_DEMO
    gfxdemo::onContext();
#endif
    MARK_DIRTY;
    LOGI("lifecycle: GPU resources restored for context #%d", sContextGen);
}

extern "C" JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_resize(JNIEnv*,jobject,jint w,jint h){
    SimLock::Guard guard;
    // onSurfaceChanged fires on EVERY resume / surface recreation, usually with the SAME size. The UI layout depends on the
    // size only, so only a real size change rebuilds it (a rebuild resets every widget). A same-size call just re-applies
    // the viewport to the (possibly new) surface.
    const bool sizeChanged = ((float)w != gScreenW) || ((float)h != gScreenH);
    LOGI("lifecycle: surface changed %dx%d (was %.0fx%.0f) -> %s", w, h, gScreenW, gScreenH,
         sizeChanged ? "size changed: relayout" : "same size: UI kept");
    glViewport(0,0,w,h);
#ifdef ALPHA_GFX_DEMO
    gfxdemo::onResize(w, h);
#endif
    if (sizeChanged) {
        gScreenW=w;gScreenH=h;
        DP::screenW=(float)w;DP::screenH=(float)h;
        gBatch.screenW=(float)w;gBatch.screenH=(float)h;
        SCREENS.screenW = TOAST.screenW = gScreenW; SCREENS.screenH = TOAST.screenH = gScreenH;   // the screen stack and the toasts lay out against this
        SceneUi::onResize((float)w, (float)h); TDWorld::resize(w,h);   // re-layout; the views are never rebuilt
    }
    sLastTime=std::chrono::steady_clock::now(); MARK_DIRTY;
}

// extern "C" JNIEXPORT void JNICALL
// Java_com_alpha_naty_Qua_render(JNIEnv*,jobject){
    // float dt=getDt(); gFrameDt=dt;
    // // NEW: Reset per-frame arena (O(1) — just resets bump pointer)
    // // Must be first thing each frame so world-tri scratch etc. reuse safely.
    // MemoryManager_beginFrame();
    // if(!gInitialized){
        // if(gScreenW<=1||gScreenH<=1) return;
        // onStart(); gAppState=AppState::RUNNING;
        // sLastTime=std::chrono::steady_clock::now(); gInitialized=true;
        // LOGI("lazy-init done");
    // }
    // if(gAppState!=AppState::RUNNING) return;
    // tick(dt); onRender();
// }

// ── Frame budget: cap dt to avoid spiral-of-death on slow devices ──────────
static constexpr float kMaxDt = 0.05f;   // 20 fps floor

// ── Battery: skip rendering if nothing changed (dirty flag) ──────────────────
// Dirty flag is set by: any UI interaction, player movement, animation tick.
// When idle (no input, no animation), the engine sleeps the render thread.
static bool gNeedsRender = true;
static int  gForceFrames  = 2;   // always render first N frames after resume

extern "C" JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_render(JNIEnv*, jobject) {
    TDWorld::markGLThread();      // this is the GL thread: meshes / textures of script-spawned nodes are loaded here (flushPendingGLWork)
    const float rawDt = getDt();
    // Animation / anything wall-clock driven gets the TRUE frame time so it
    // plays at the same speed at 15 fps and at 60 fps (time-based, not
    // frame-based). Only the per-frame UI/input tick below keeps the 50 ms cap.
    gFrameDt = rawDt;
    float dt = (rawDt > kMaxDt) ? kMaxDt : rawDt;
    MemoryManager_beginFrame();
#ifdef ALPHA_GFX_DEMO
    {   // visual-demo build: the new graphics module draws a test scene instead of the game; nothing of the game boots (no scripts, no sim thread)
        gEngineCoreReady.store(true, std::memory_order_release);   // lets the Java splash dismiss
        if (gScreenW > 1 && gScreenH > 1 && CompatRenderer::frameBegin()) { gfxdemo::render(rawDt); CompatRenderer::frameEnd(); }
        return;
    }
#endif

    if (!gInitialized) {
        if (gScreenW <= 1 || gScreenH <= 1) return;
        // Lightweight only: queue up the boot work. None of the heavy steps run yet — that happens
        // incrementally below, one step per frame, so this stays instant.
        buildLoadSteps();
        SimThread::setTick(simTick);
        SimThread::start();          // the VM + engine logic live on this thread from now on
        gAppState    = AppState::RUNNING;
        sLastTime    = std::chrono::steady_clock::now();
        gInitialized = true;
        LOGI("loading started");
    }
    if (gAppState != AppState::RUNNING) return;

    if (!gLoadFinished) {
        // Boot: one unit of work per frame, then the frame is drawn anyway (the splash screen covers it). Script work runs on the simulation thread meanwhile.
        runLoadStep();
        if (!CompatRenderer::frameBegin()) return;
        {
            SimLock::Guard guard;
            TIMERS.update(dt);
            ANIM.update(dt);     // screen transitions keep animating
            TOAST.update(dt);
            MARK_DIRTY;
            onRender();          // TDWorld::render() safely no-ops until TDWorld::init() has run
        }
        CompatRenderer::frameEnd();

        return;
    }

    // A scene switch (SceneManager: LoadScene / LoadSceneAsync, requested by a script) is running: one loading step per frame. The frame is drawn
    // as usual, so an overlay canvas (the script-driven loading screen) shows on top; the game itself does not step (see simTick).
    if (SceneManager::pump()) {
        if (!CompatRenderer::frameBegin()) return;
        {
            SimLock::Guard guard;
            TIMERS.update(dt);
            ANIM.update(dt);
            TOAST.update(dt);
            MARK_DIRTY;
            onRender();
        }
        CompatRenderer::frameEnd();
        return;
    }

    // Loading is over: from here on the simulation thread steps the game by itself.
    if (!gSimTicking) { gSimTicking = true; SimThread::enableTicking(true); }

    // ── COMPAT: frame begin check ─────────────────────────────────────────
    if (!CompatRenderer::frameBegin()) return; // skip frame on hang recovery

    // ── The GL thread only renders. The lock is held for the draw and for nothing else: the swap / vsync wait that
    //    follows is when the simulation thread runs its step.
    trackFPS(gFrameDt);   // real frame time
    FramePacing::beginFrame(gFrameDt);   // waits for the GPU to be within render.maxFramesInFlight frames (the simulation steps meanwhile); dynamic resolution
    {
        const uint64_t waitFrom = Prof::nowNs();
        SimLock::Guard guard;
        Prof::addCpuNs(Prof::CpuLockGl, Prof::nowNs() - waitFrom);     // the HUD shows how long the draw waited for a running sim tick
        onRender();
    }
    FramePacing::endFrame();             // this frame's fence

    // ── COMPAT: frame end ─────────────────────────────────────────────────
    CompatRenderer::frameEnd();
    SimThread::notifyFrame();     // the swap returned (vsync): the simulation steps once for the next frame, with the input gathered so far
}

extern "C" JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_notifyWebHidden(JNIEnv*,jobject){MARK_DIRTY;}

extern "C" JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_touch(JNIEnv*,jobject,jfloat x,jfloat y,jint a){
    MARK_DIRTY; SimLock::Guard guard; dispatchPointer(0,x,y,(int)a);
}

extern "C" JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_touchMulti(JNIEnv* env,jobject,
    jfloatArray jxs,jfloatArray jys,jintArray jids,jintArray jas,jint cnt){
    if(cnt<=0) return; MARK_DIRTY;
    jfloat* xs=env->GetFloatArrayElements(jxs,nullptr);
    jfloat* ys=env->GetFloatArrayElements(jys,nullptr);
    jint* ids=env->GetIntArrayElements(jids,nullptr);
    jint* as=env->GetIntArrayElements(jas,nullptr);
    {
        SimLock::Guard guard;      // the UI state the touches change is what the scripts poll
        for(int i=0;i<(int)cnt;i++) if(as[i]==0) dispatchPointer(ids[i],xs[i],ys[i],0);
        for(int i=0;i<(int)cnt;i++) if(as[i]==2) dispatchPointer(ids[i],xs[i],ys[i],2);
        for(int i=0;i<(int)cnt;i++) if(as[i]==1) dispatchPointer(ids[i],xs[i],ys[i],1);
    }
    env->ReleaseFloatArrayElements(jxs,xs,JNI_ABORT);
    env->ReleaseFloatArrayElements(jys,ys,JNI_ABORT);
    env->ReleaseIntArrayElements(jids,ids,JNI_ABORT);
    env->ReleaseIntArrayElements(jas,as,JNI_ABORT);
}

// Full-fidelity touch stream for scripts (phases Began/Moved/Ended/Cancelled, pressure, event time). The legacy touchMulti above still
// drives the UI widgets; this one feeds AlphaInput::System. phases: 0 began, 1 moved, 3 ended, 4 cancelled.
extern "C" JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_inputTouch(JNIEnv* env,jobject,jfloatArray jxs,jfloatArray jys,jintArray jids,jintArray jph,jfloatArray jpr,jlong timeMs,jint cnt){
    if(cnt<=0||cnt>AlphaInput::kMaxTouches) return;
    jfloat* xs=env->GetFloatArrayElements(jxs,nullptr);
    jfloat* ys=env->GetFloatArrayElements(jys,nullptr);
    jint* ids=env->GetIntArrayElements(jids,nullptr);
    jint* ph=env->GetIntArrayElements(jph,nullptr);
    jfloat* pr=jpr?env->GetFloatArrayElements(jpr,nullptr):nullptr;
    { SimLock::Guard guard; AlphaInput::System::get().touchBatch((int)cnt,xs,ys,ids,ph,pr,(double)timeMs); }
    env->ReleaseFloatArrayElements(jxs,xs,JNI_ABORT); env->ReleaseFloatArrayElements(jys,ys,JNI_ABORT);
    env->ReleaseIntArrayElements(jids,ids,JNI_ABORT); env->ReleaseIntArrayElements(jph,ph,JNI_ABORT);
    if(pr) env->ReleaseFloatArrayElements(jpr,pr,JNI_ABORT);
}

// Hardware / on-screen keyboard, gamepad and media keys. Returns true when a script asked to swallow the key (Input.ConsumeKey);
// by default nothing is consumed, so Back / Volume behave exactly as before.
extern "C" JNIEXPORT jboolean JNICALL
Java_com_alpha_naty_Qua_key(JNIEnv*,jobject,jint action,jint keyCode,jint meta,jint unicode,jboolean repeat,jlong timeMs){
    SimLock::Guard guard;
    return AlphaInput::System::get().keyEvent((int)action,(int)keyCode,(int)meta,(int)unicode,repeat!=JNI_FALSE,(double)timeMs) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_com_alpha_naty_Qua_pause(JNIEnv*,jobject){
    { SimLock::Guard guard; AlphaInput::System::get().reset(); }   // no key may stay "down" across a pause, no finger across a lost surface
    onPause();
}
extern "C" JNIEXPORT void JNICALL Java_com_alpha_naty_Qua_resume(JNIEnv*,jobject){onResume();MARK_DIRTY;}
extern "C" JNIEXPORT void JNICALL Java_com_alpha_naty_Qua_destroy(JNIEnv*,jobject){onDestroy();}
extern "C"
JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_nativeOnTextChanged(
    JNIEnv* env,
    jclass,
    jstring text)
{
    SimLock::Guard guard;
    if (!EditText::gActiveEditText) return;
    const char* str =
        env->GetStringUTFChars(text, 0);
    EditText::gActiveEditText->setText(str);
    env->ReleaseStringUTFChars(text, str);
}
extern "C"
JNIEXPORT void JNICALL
Java_com_alpha_naty_Qua_nativeOnSubmit(
    JNIEnv* env,
    jclass)
{
    SimLock::Guard guard;
    if (EditText::gActiveEditText) EditText::gActiveEditText->submit();
}

void syncAndroidKeyboardText(const std::string& text) {

    JNIEnv* env = nullptr;
    gJVM->AttachCurrentThread((void**)&env, nullptr);

    jclass cls =
        env->GetObjectClass(gActivity);

    jmethodID mid =
        env->GetMethodID(
            cls,
            "syncKeyboardText",
            "(Ljava/lang/String;)V"
        );

    jstring jtext =
        env->NewStringUTF(text.c_str());

    env->CallVoidMethod(
        gActivity,
        mid,
        jtext
    );

    env->DeleteLocalRef(jtext);
}