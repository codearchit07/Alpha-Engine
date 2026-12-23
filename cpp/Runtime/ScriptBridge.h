#pragma once
#include <functional>
#include <string>
#include <vector>
// =============================================================================
// Runtime/ScriptBridge.h — the ONLY seam between the engine and the GScript VM
// =============================================================================
// Everything the engine may do with scripts is declared here, in plain C++
// types. No gs_*.h include, no VM type (Value/RegInterp/GC/StructObj) appears
// in this header or in anything that includes it. Only ScriptBridge.cpp
// includes VM headers, so upgrading the VM (cpp/vm/) can only ever break that
// one file — see docs/VM_UPGRADE.md for the exact VM surface it uses and
// tools/check_vm_isolation.sh which enforces the rule.
//
// ONE SHARED VM
//   All scripts compile together into ONE program running in ONE VM (each VM
//   allocates a ~1M-entry register stack, so a VM per script is not an
//   option). Consequence: scripts can call each other's classes/static methods
//   directly, and every script file must be known before LoadScripts().
//
// SCRIPT CONVENTION (Unity-style; "Foo.gs" defines `public class Foo`)
//   Every script extends a built-in `NodeScript` base class (see
//   ScriptBridge.cpp) — REQUIRED, not optional, because that's what makes
//   the node reachable at all:
//
//   public class Foo : NodeScript {
//       public override void Start()            { this.SetPosition(...); }
//       public override void Update(float dt)   { this.Translate(...); }
//       public override void FixedUpdate(float dt) {}
//       public override void LateUpdate(float dt)  {}
//       public override void OnDestroy()          {}
//       public void OnCollisionEnter(CollisionInfo collision) {}   // also Stay / Exit
//       public void OnTriggerEnter(CollisionInfo other)   {}   // also Stay / Exit
//   }
//
//   NO CONSTRUCTOR — not on Foo, not ever. The bridge constructs every script
//   with zero arguments and injects the owning node directly afterward (see
//   makeInstance() in ScriptBridge.cpp); there is no `self` parameter to
//   accept and no field to assign. `this.Translate(...)`, `this.GetPosition()`,
//   `Position`, `Translate(..)`, `GetComponent<Character3D>()` etc. call straight through to the owning node —
//   NodeScript forwards them, the same way a Unity MonoBehaviour calls
//   `transform.Translate(...)`, except there isn't even a `transform.` hop.
//   GetNode() is the one escape hatch when a script genuinely needs its own
//   node as a plain Node3D (e.g. to pass to another API).
//   Method names match NodeScript.h (the native/C++ script base class)
//   exactly, so GScript and native scripts follow one convention. Any
//   lifecycle or forwarding method a script overrides must say `override`
//   (GScript rule); anything left un-overridden costs nothing per frame.
//   Fields must be accessed as `this.x` (GScript language rule).
//   Any other method can be invoked from C++ with SendMessage().
// =============================================================================
#include "ScriptTypes.h"
namespace TDWorld { struct CollisionInfo; }   // world/Collider.h
#include <string>
#include <vector>

struct Node3D;
struct NodeObject;

namespace ScriptBridge {

// Bumped when THIS header's contract changes (not when the VM changes).
constexpr int kBridgeApiVersion = 2;

// Reads a whole text file (res:// path). Return false if it can't be read.
// Injected (instead of the bridge calling FileSystem itself) so the bridge
// has no engine dependency at all and can be unit-tested on a desktop.
using SourceReader = bool (*)(const char* path, std::string& out);
void SetSourceReader(SourceReader reader);

bool Init();       // call once, after all ScriptAPI::Bind*() registrations
void Shutdown();   // frees every instance and the VM

// Compiles ALL `files` (+ the auto-generated engine API declarations) into the
// shared VM. Each file must define a class named after the file. On error
// returns false and LastError() has "file:line: message" lines; nothing is
// instantiable afterwards. Calling it again rebuilds from scratch and
// invalidates every existing handle (used on scene reload / hot reload).
bool LoadScripts(const std::vector<std::string>& files);

// Precompiled scripts (.gsrc). LoadScripts() compiles the sources; if SetCompiledOutput(path) was called before, it also writes the
// compiled program to `path` (and a "<path>.api" fingerprint of the engine API it was built against). LoadCompiled(path) loads such
// a file instead of compiling: no .gs source needs to ship. See Runtime/ScriptCatalog.h.
void        SetCompiledOutput(const std::string& gsrcPath);
// Debug builds: after the bundle is built, every script is also compiled on its own (with the scripts it references) into <dir>/<Class>.gsrc.
void SetCompiledScriptsDir(const std::string& dir);
bool        LoadCompiled(const char* gsrcPath);           // res://scripts/game.gsrc or a device path
std::string ApiFingerprint();
bool IsLoaded();
const std::string& LastError();

// Once per simulation tick: runs what the G# task runtime has ready (`await` continuations, timers, finished worker jobs) and
// ticks the coroutines (`yield return`). Implemented by scripts/EngineLoop.gs (Native.Pump() + Coroutines.Tick(dt)).
// A no-op when that script is not loaded. Call it from the simulation thread, the thread that runs scripts.
void Pump(float dt);

// Creates an instance of the class defined by `gsFilePath` (must have been in
// LoadScripts) bound to `owner`. kInvalidScriptHandle + logged reason on error.
ScriptHandle Instantiate(const char* gsFilePath, NodeObject* owner);
ScriptHandle InstantiateClass(const char* className, NodeObject* owner);   // by script class name (AttachComponent<T>())

// ── Component lookup (backs GetComponent<T>() / GetComponents<T>() in scripts) ──
// Live script instances whose class is `cls` OR DERIVES FROM IT (so GetComponents<Enemy>()
// also returns a Zombie : Enemy). node == nullptr -> any node, otherwise only that node's.
std::vector<ScriptHandle> FindScripts(const std::string& cls, NodeObject* object);
bool KnowsScriptClass(const std::string& cls);       // a script class with this name was loaded
NodeObject* OwnerOf(ScriptHandle h);                // the object (Node3D or View) the script is attached to

// ── [Export] fields (replaces the old Param*() calls) ───────────────────────
// A script field marked  [Export]  /  [Export("some.config.path")]  is offered to the host when
// the script object is constructed. The provider fills `out` and returns true to override the
// script's own initial value, or returns false to keep it. `owner` is the node the script is
// being attached to (valid during construction), so values can be per node.
struct ExportQuery {
    std::string className, fieldName, typeName;   // typeName = the declared GScript type ("float", "Vector3", ...)
    std::string key;                              // the [Export("...")] argument, "" if none
    Node3D*     owner = nullptr;
};
struct ExportValue {
    enum class Kind { None, Bool, Int, Float, String, Vec3, Node } kind = Kind::None;
    Node3D* node = nullptr;                       // Kind::Node: a NodeObject / Node3D-typed field (DataObject prefab references)
    bool b = false; int i = 0; float f = 0.f; std::string s; float v[3] = {0.f, 0.f, 0.f};
    void SetBool(bool x)               { kind = Kind::Bool;   b = x; }
    void SetInt(int x)                 { kind = Kind::Int;    i = x; }
    void SetFloat(float x)             { kind = Kind::Float;  f = x; }
    void SetString(const std::string& x) { kind = Kind::String; s = x; }
    void SetNode(Node3D* n)            { kind = Kind::Node;   node = n; }
    void SetVec3(float x, float y, float z) { kind = Kind::Vec3; v[0] = x; v[1] = y; v[2] = z; }
};
using ExportProvider = std::function<bool(const ExportQuery&, ExportValue&)>;
void SetExportProvider(ExportProvider p);            // call before LoadScripts()
// DataObject (Unity's ScriptableObject): an instance of a script class with NO owner node. [Export] fields are filled from
// `values` (called per field, owner == nullptr). Release() it like any handle. See Assets.LoadDataObject<T>() (assets/api/Assets.gs).
ScriptHandle InstantiateData(const char* className, const ExportProvider& values);
std::string  AssetPacketsOf(const std::string& cls);       // the folder of [AssetPackets("Weapons/")], "" if none
bool         ReadAssetText(const char* resPath, std::string& out);
void Release(ScriptHandle h);      // does NOT call OnDestroy (CallDestroy first)
bool IsValid(ScriptHandle h);

// Lifecycle. All are safe no-ops on invalid handles or when the script does
// not define that method; a script exception is logged and swallowed so one
// broken script cannot take down the frame.
void CallAwake      (ScriptHandle h);
void CallStart      (ScriptHandle h);
void CallUpdate     (ScriptHandle h, float dt);
void CallFixedUpdate(ScriptHandle h, float dt);
void CallLateUpdate (ScriptHandle h, float dt);
void CallDestroy    (ScriptHandle h);
void CallMove       (ScriptHandle h);   // OnMove(): the fixed-step movement hook, before FixedUpdate

enum class ContactEvent { CollisionEnter, CollisionStay, CollisionExit,
                          TriggerEnter,   TriggerStay,   TriggerExit };
// OnCollisionEnter(CollisionInfo c) / OnTriggerEnter(CollisionInfo c) ...: the script gets the contact (valid during the call)
void CallContact(ScriptHandle h, ContactEvent ev, const TDWorld::CollisionInfo& info);

// Call any zero-argument script method by name (Unity's SendMessage).
// Returns true if the method exists and ran.
bool SendMessage(ScriptHandle h, const char* method);
bool HasMethod  (ScriptHandle h, const char* method);   // zero-arg or any-arg presence

// The generated `native class` declarations of the string-keyed services (Scene, Game, Physics ...). The native node
// types, Transform and Vector3 are declared by assets/api/*.gs instead. For docs / editor autocomplete / debugging.
std::string GenerateApiDeclarations();

} // namespace ScriptBridge
