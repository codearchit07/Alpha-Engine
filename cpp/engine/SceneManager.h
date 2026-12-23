#pragma once
// =============================================================================
// engine/SceneManager.h - scenes: Single / Added loading, async loading with progress (the scene list itself is DataObjects: Scenes.gs)
// =============================================================================
// A SCENE is an <AlphaScene> file (cpp/world/SceneLoader.cpp) plus the <Script> elements inside it. The scene LIST is data:
// assets/Scenes/<Name>.toml (SceneData: File, Screen, IsBoot), looked up by Scenes.gs, which calls request() through SceneManager.LoadFile.
//
// PROGRESS (SceneManager.Progress(op)): 0.00 request queued, 0.10 scene file read, 0.30 scene parsed, 0.65 assets prepared,
// 0.90 scene integrated (scripts attached and started, batch baked), 1.00 scene activated.
//
// The engine draws NO loading UI. The first scene is covered by the Java splash screen (dismissed when it is ready); after that a script
// shows whatever it wants (an overlay canvas, see ui/loading.xml + Loading.gs) and reads SceneManager.IsLoading / LoadProgress / LoadLabel.
//
// Loading a scene is a list of small STEPS run one per rendered frame, so the progress numbers really advance:
//   [Single, something loaded]  Leaving (scripts destroyed on the sim thread) -> Unloading (world cleared, renderer kept)
//   Loading <file> -> scene steps from the app (Hooks::extraSteps) -> Attaching scripts -> Starting scripts
//   -> Optimizing -> Ready (the scene's UI screen is shown, ticking resumes)
//
//   Mode::Single   replace everything that is loaded (the old scene is unloaded first)
//   Mode::Added    load on top of what is there; nothing is unloaded (names must not collide: findNode() returns the first)
//
// Threads: request() may be called from any thread (a script calls it on the simulation thread); pump() runs on the GL thread.
// While a load runs the simulation thread steps NOTHING of the game (no physics, no scene scripts): only scripts that are marked
// persistent (view scripts of a persistent canvas) keep updating, so a loading screen can animate.
// =============================================================================
#include <functional>
#include <string>
#include <vector>

namespace SceneManager {

enum class Mode { Single = 0, Added = 1 };       // same numbers as the G# SceneMode enum (assets/api/SceneMode.gs)

struct SceneDef {
    std::string name;      // "World"
    std::string file;      // "World_Scene.xml"  (res:// relative, the form TDWorld::loadScene takes)
    std::string screen;    // UI screen to show when the scene is ready ("" = leave the screen alone)
};

// one unit of loading work. fn runs once on the GL thread; poll (optional) is called every frame afterwards until it returns
// true - used for work that runs on the simulation thread (the VM lives there).
struct Step {
    std::string               label;
    std::function<void()>     fn;
    std::function<bool()>     poll;
    float                     frac = -1.f;   // the progress (0..1 of the whole load) when this step STARTS; < 0 = its place in the list
};

// what the application layer provides (the parts that live above the engine): see app/AndroidEntry.cpp
struct Hooks {
    std::function<void(const char*)>               showScreen;    // show a UI screen by name
    std::function<void()>                          onUnload;      // the old scene is about to be unloaded: drop pointers into it
    // Script lifecycle (implemented by the entry layer on top of Runtime/; engine/ must not include Runtime/). A null hook = no scripts.
    std::function<void()>                          buildUi;          // inflate the scene's XML canvases: GL thread, under SimLock (fonts and textures are GL objects)
    std::function<void()>                          destroyScripts;   // ScriptSystem::DestroyAll() then ScriptBindings::ClearNodeParams(); called under SimLock
    std::function<void(const char*, bool)>         attachScripts;    // ScriptManifest::Attach(scene, explicitOnly = additive load)
    std::function<void()>                          startScripts;     // ScriptSystem::AwakeAll() then StartAll(); called under SimLock
    std::function<void(const SceneDef&, Mode, std::vector<Step>&)> extraSteps;   // scene-specific steps, run after the scene file
};

void setHooks(const Hooks& h);

// Ask for a scene (the game's scene list is DataObjects: assets/Scenes/*.toml, Scenes.gs). Returns an operation id (> 0), or 0 if the def has no file.
//   async true : one step per rendered frame, the frames in between are drawn (LoadSceneAsync)
//   async false: the whole load runs inside one pump() call (LoadScene; a one-frame hitch)
int  request(const SceneDef& def, Mode mode, bool async = true);

// GL thread, once per frame (also while the game runs): starts a queued load and runs one step of it.
// Returns true while a load is in flight - the caller then draws the loading frame instead of the game frame.
bool pump();

bool        loading();                    // a load is running or queued (any thread)
float       progress(int op);             // 0..1 (1 when finished or unknown)
float       loadProgress();               // 0..1 of the load that is running now (1 when none)
std::string loadLabel();                  // what the running load is doing right now ("" when none)
bool        firstLoadFinished();          // the first load since launch is over (it worked or not): the splash screen may go
bool        isDone(int op);
std::string activeScene();                // the scene of the last finished Single load ("" before the first)
bool        isLoaded(const char* name);   // loaded and not unloaded since
int         generation();                 // +1 every time a load finishes: scripts that cache nodes compare it to know they went stale

} // namespace SceneManager
