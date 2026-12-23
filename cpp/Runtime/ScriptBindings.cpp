#include <algorithm>
#include "io/FileSystem.h"
// =============================================================================
// Runtime/ScriptBindings.cpp — built-in scripting API. VM-free (see header).
// =============================================================================
// Script-side view (auto-declared from these registrations by the bridge).
// Every name is capitalized (Unity/NodeScript.h convention used throughout
// this engine — see NodeScript in ScriptBridge.cpp for the matching lifecycle
// method names):
//
//   Debug.Log(string) / Warn / Error
//   Time.DeltaTime()  Time.Now()
//   Input.Axis("Horizontal" / "Vertical") = the look drag (pixels since last read). Movement / buttons: scripts read the UI
//   widgets — GetComponent<Joystick>("move-joystick").AxisX() etc., see UIBindings.cpp
//   Vector3.Lerp(a, b, t)
//   SceneManager.LoadFile(file, screen, name, mode, async) -> operation id  Progress(op)  IsDone(op)  LoadProgress()  LoadLabel()   (Scenes.gs is the game-side API)
//        ActiveScene()  IsLoaded(name)  IsLoading()  Generation()   (G#: SceneMode / AsyncOperation, assets/api)
//   Scene.Find(name)  FindById(id)  Player()  Create(name)
//        NodeCount()  NodeAt(i)
//   Physics.Raycast(origin, dir, maxDist [, layerMask [, ignore]]) -> bool (triggers included)
//        Physics.HitNode() / HitPoint() / HitNormal() / HitDistance()  Physics.CheckSphere(center, r)
//   Camera3D (GetComponent<Camera3D>()): Yaw Pitch Fov (properties),
//        RotateBy Shake ShakeStep Forward (methods)
//   Node3D:        GetId/GetName/GetKind, GetPosition/SetPosition (also Rotation/Scale),
//                  Translate, LookAt, Forward, Right, Parent(), ChildCount(),
//                  Child(i), LoadMesh(path), AddScript(path), SendMessage(name),
//                  AsCharacter() AsMesh() AsStaticBody()   <- typed views
//   Character3D:   GetHealth/SetHealth, GetTeam/SetTeam, IsPlayer/IsAI/IsDead,
//                  Damage(n), Node()
//   Mesh3D:        GetVisible/SetVisible, Node()
//   StaticBody3D:  HasCollider(), AddBox/AddSphere/AddCapsule,
//                  RemoveCollider(), Node()
//
// Typed views mirror nodes/Nodes.h: Node3D itself stays a plain transform/identity
// handle; kind-specific data is only reachable through its own view.
//
// These are named methods (GetX()/SetX(v)), not GScript "property sugar"
// (node.X = v) — the VM auto-registers a property from a literal lowercase
// get_/set_ prefix pair (see docs/VM_UPGRADE.md), which these names don't use
// on purpose, to keep the call style explicit and unambiguous. Renaming to
// get_X/set_X later would add that sugar without any other change.
// =============================================================================
#include "ScriptBindings.h"
#include "world/NodeRig.h"
#include "world/SceneHooks.h"
#include "engine/SceneManager.h"
#include "ScriptAPI.h"
#include "foundation/EngineSettings.h"
#include "foundation/MiniJson.h"
#include "foundation/MiniToml.h"
#include "foundation/DataObjectList.h"

#include "world/World.h"
#include "world/World.h"
#include "ScriptSystem.h"
#include "ScriptComponent.h"
#include "Runtime/PhysicsBindings.h"
#include "Runtime/ParticleBindings.h"
#include "Runtime/InputBindings.h"
#include "world/SceneHooks.h"
#include "scripts/PlayerCommon.h"   // Cam::, CLAMP01

#include <chrono>
#include <map>
#include <string>

#define TAG "Script"
#include "foundation/Log.h"

extern float gSimDt;     // app/AndroidEntry.cpp — real time of the current simulation step

// true if `k` hangs (at any depth) under `root` through parentId
static bool isInSubtree(const Node3D* root, const Node3D* k) {
    int id = k->parentId;
    for (int depth = 0; id >= 0 && depth < 32; depth++) {
        if (id == root->id) return true;
        const Node3D* p = TDWorld::findNodeById(id);
        if (!p) return false;
        id = p->parentId;
    }
    return false;
}

namespace ScriptBindings {
// GetComponent<T>() for ANY NodeObject: a script class (the object's own first, then the first in the scene) or a native component type
// (this node, its children; the camera anywhere). A View has no node, so only script classes and Camera3D can be found from one.
void FindComponentFor(NodeObject* obj, ScriptAPI::Call& c) {
    Node3D* self = asObject<Node3D>(obj);   // null for a View: no own node, no subtree; script classes and the camera are still found
        const std::string type = c.GetString(0);
        if (ScriptBridge::KnowsScriptClass(type)) {
            auto own = ScriptBridge::FindScripts(type, obj);
            if (!own.empty()) { c.ReturnScript(own[0]); return; }
            auto all = ScriptBridge::FindScripts(type, nullptr);
            if (!all.empty()) { c.ReturnScript(all[0]); return; }
            c.ReturnNode(nullptr);
            return;
        }
        if (const ScriptAPI::NodePredicate* has = ScriptAPI::ComponentPredicate(type)) {
            // A native component is looked up on THIS node, then in its children. It is never "the first one in the world":
            // that made every node (ground, house, tree) look like a Character3D to a script that asks other.GetComponent<Character3D>().
            // The one exception is the camera, of which a scene has exactly one (it may sit beside the node, not under it).
            if (self && (*has)(self)) { c.ReturnObject(type.c_str(), self); return; }
            for (int i = 0; self && i < TDWorld::getNodeCount(); i++) {
                Node3D* k = TDWorld::getNodeAt(i);
                if (k && k != self && (*has)(k) && isInSubtree(self, k)) { c.ReturnObject(type.c_str(), k); return; }
            }
            if (type == "Camera3D")
                for (int i = 0; i < TDWorld::getNodeCount(); i++) {
                    Node3D* k = TDWorld::getNodeAt(i);
                    if (k && (*has)(k)) { c.ReturnObject(type.c_str(), k); return; }
                }
            c.ReturnNode(nullptr);
            return;
        }
        LOGW("GetComponent<%s>(): '%s' is neither a loaded script class nor a registered component type", type.c_str(), type.c_str());
        c.ReturnNode(nullptr);
}
void FindComponentsFor(NodeObject* obj, ScriptAPI::Call& c) {
    Node3D* self = asObject<Node3D>(obj);
        const std::string type = c.GetString(0);
        if (ScriptBridge::KnowsScriptClass(type)) {
            std::vector<ScriptHandle> out = ScriptBridge::FindScripts(type, obj);       // own node first
            for (ScriptHandle h : ScriptBridge::FindScripts(type, nullptr)) {
                bool dup = false;
                for (ScriptHandle o : out) if (o.index == h.index && o.generation == h.generation) { dup = true; break; }
                if (!dup) out.push_back(h);
            }
            c.ReturnScripts(out);
            return;
        }
        std::vector<Node3D*> nodes;
        if (const ScriptAPI::NodePredicate* has = ScriptAPI::ComponentPredicate(type)) {
            if (self && (*has)(self)) nodes.push_back(self);
            for (int i = 0; i < TDWorld::getNodeCount(); i++) {
                Node3D* k = TDWorld::getNodeAt(i);
                if (k && k != self && (*has)(k)) nodes.push_back(k);
            }
        } else {
            LOGW("GetComponents<%s>(): '%s' is neither a loaded script class nor a registered component type", type.c_str(), type.c_str());
        }
        c.ReturnObjects(type.c_str(), nodes);
}
} // namespace ScriptBindings

namespace {

using ScriptAPI::Type;
using ScriptAPI::Call;
using ScriptAPI::Vec3;

TDWorld::Vector3 tv(const Vec3& v)             { return TDWorld::Vector3(v.x, v.y, v.z); }
Vec3             sv(const TDWorld::Vector3& v) { return Vec3{v.x, v.y, v.z}; }


TDWorld::Vector3 gClipNormal = TDWorld::Vector3(0, 1, 0);   // last Physics.SphereClip contact normal
float gShakeClock = 0.f;                                      // Camera3D.ShakeStep phase

double nowSeconds() {
    using namespace std::chrono;
    static const auto t0 = steady_clock::now();
    return duration<double>(steady_clock::now() - t0).count();
}

// Per-node parameters (<Param> elements of a scene <Script>), keyed by node id.
std::map<int, mj::Value> gNodeParams;

// Clone `src` and give the clone the same scripts (never copies scripts off the local player: that would create a second
// PlayerMover / Camera driver).
static Node3D* instantiateNode(Node3D* src, const TDWorld::Vector3& pos, const TDWorld::Vector3& rot) {
    if (!src) { LOGE("Instantiate: source is null"); return nullptr; }
    Node3D* n = TDWorld::cloneNode(src, pos, rot);
    if (!n) { LOGE("Instantiate('%s'): node limit reached or node can't be cloned", src->name); return nullptr; }
    if (!isLocalPlayer(src)) {
        for (TDWorld::ScriptComponent* sc : src->GetScriptComponents()) AddScriptComponent(n, sc->ScriptName());   // one component per script
    }
    return n;
}

void registerDebug() {
    ScriptAPI::BindStatic("Debug", "Log",   Type::Void, {{Type::String, "msg"}}, [](Call& c) { LOGI("%s", c.GetString(0).c_str()); });
    ScriptAPI::BindStatic("Debug", "Warn",  Type::Void, {{Type::String, "msg"}}, [](Call& c) { LOGW("%s", c.GetString(0).c_str()); });
    ScriptAPI::BindStatic("Debug", "Error", Type::Void, {{Type::String, "msg"}}, [](Call& c) { LOGE("%s", c.GetString(0).c_str()); });
}

void registerTimeInput() {
    ScriptAPI::BindStatic("Time", "DeltaTime", Type::Float, {}, [](Call& c) { c.ReturnFloat(gSimDt); });
    ScriptAPI::BindStatic("Time", "Now",       Type::Float, {}, [](Call& c) { c.ReturnFloat((float)nowSeconds()); });

    // Input.Axis(name): the look drag. "Horizontal" / "Vertical" = how many pixels the finger that is steering the view
    // (right half of the screen, or the fire stick) moved since the last time this axis was read; reading it consumes it.
    // The script decides what it means (Camera.gs: yaw / pitch, scaled by its own sensitivity). Unknown name = 0.
    ScriptAPI::BindStatic("Input", "Axis", Type::Float, {{Type::String, "name"}}, [](Call& c) {
        const std::string n = c.GetString(0);
        float v = 0.f;
        if      (n == "Horizontal") { v = gLookDX; gLookDX = 0.f; }
        else if (n == "Vertical")   { v = gLookDY; gLookDY = 0.f; }
        c.ReturnFloat(v);
    });
    InputBindings::registerAll();   // keys, multi-touch, gestures (Runtime/InputBindings.cpp)
    // (Vector3.Lerp is a script method of the Vector3 struct, assets/api/Vector3.gs. Do NOT bind a native class named after a
    // script struct: it used to make every Vector3{..} an empty shell and crashed the native boundary.)
}

void registerScene() {
    ScriptAPI::BindStatic("Scene", "Find",     Type::Node, {{Type::String, "name"}}, [](Call& c) { c.ReturnNode(TDWorld::findNode(c.GetString(0).c_str())); });
    ScriptAPI::BindStatic("Scene", "FindById", Type::Node, {{Type::Int, "id"}},      [](Call& c) { c.ReturnNode(TDWorld::findNodeById(c.GetInt(0))); });
    ScriptAPI::BindStatic("Scene", "Player",   Type::Node, {},                       [](Call& c) { c.ReturnNode(TDWorld::getPlayer()); });
    // The local player's physics position as a plain Vector3 (zero when there is no player yet).
    // Cameras / followers should use this instead of caching the player node and calling GetPosition on it.
    ScriptAPI::BindStatic("Scene", "PlayerPosition", Type::Vec3, {}, [](Call& c) {
        Node3D* pl = TDWorld::getPlayer();
        c.ReturnVec3(pl ? sv(pl->GetPosition()) : Vec3{0.f, 0.f, 0.f});
    });
    ScriptAPI::BindStatic("Scene", "HasPlayer", Type::Bool, {}, [](Call& c) { c.ReturnBool(TDWorld::getPlayer() != nullptr); });
    // Create nodes AS the struct they need to be: Create = a basic Node3D (identity + Transform only);
    // CreateMesh = Mesh3D (give it a mesh with LoadMesh); CreateCollision = Collision3D (give it a shape with AddBox ...).
    ScriptAPI::BindStatic("Scene", "Create", Type::Node, {{Type::String, "name"}}, [](Call& c) {
        Node3D* n = TDWorld::createNode<Node3D>(c.GetString(0).c_str());
        if (!n) LOGE("Scene.Create: node limit reached");
        c.ReturnNode(n);
    });
    ScriptAPI::BindStatic("Scene", "CreateMesh", Type::Object, {{Type::String, "name"}}, [](Call& c) {
        Node3D* n = TDWorld::createNode<Mesh3D>(c.GetString(0).c_str());
        if (!n) LOGE("Scene.CreateMesh: node limit reached");
        c.ReturnObject("Mesh3D", n);
    }, "Mesh3D");
    ScriptAPI::BindStatic("Scene", "CreateCollision", Type::Object, {{Type::String, "name"}}, [](Call& c) {
        Node3D* n = TDWorld::createNode<Collision3D>(c.GetString(0).c_str());
        if (!n) LOGE("Scene.CreateCollision: node limit reached");
        c.ReturnObject("Collision3D", n);
    }, "Collision3D");
    // Instantiate: a copy of `source` (mesh, collider, body, stats, own animation state, same scripts attached).
    //   Instantiate(source)                       -> at source's own position/rotation
    //   InstantiateAt(source, position, rotation) -> at the given position + Euler rotation (degrees)
    // Nodes are a fixed pool (MAX_NODES): park finished clones with SetActive(false) and reuse them rather than
    // instantiating without end. Returns null (and logs) when the pool is full or `source` can't be cloned.
    ScriptAPI::BindStatic("Scene", "Instantiate", Type::Object, {{Type::Object, "source", "NodeObject"}}, [](Call& c) {
        Node3D* src = c.GetNode(0);
        c.ReturnNode(instantiateNode(src, src ? src->transform.position : TDWorld::Vector3(0,0,0), src ? src->transform.rotation : TDWorld::Vector3(0,0,0)));
    }, "NodeObject");
    ScriptAPI::BindStatic("Scene", "InstantiateAt", Type::Object, {{Type::Object, "source", "NodeObject"}, {Type::Vec3, "position"}, {Type::Vec3, "rotation"}}, [](Call& c) {
        c.ReturnNode(instantiateNode(c.GetNode(0), tv(c.GetVec3(1)), tv(c.GetVec3(2))));
    }, "NodeObject");
    // Prefabs (world/SceneParseV2.h): a scene fragment file spawned at run time. Its <Script> elements are attached at the start of the next tick.
    ScriptAPI::BindStatic("Scene", "InstantiatePrefab", Type::Object, {{Type::String, "path"}, {Type::String, "name"}, {Type::Vec3, "position"}, {Type::Vec3, "rotation"}}, [](Call& c) {
        Vec3 p = c.GetVec3(2), r = c.GetVec3(3); const float pos[3] = {p.x, p.y, p.z}, rot[3] = {r.x, r.y, r.z};
        c.ReturnNode(TDWorld::instantiatePrefab(c.GetString(0).c_str(), c.GetString(1).c_str(), pos, rot, nullptr));
    }, "NodeObject");
    ScriptAPI::BindStatic("Scene", "InstantiatePrefabUnder", Type::Object, {{Type::String, "path"}, {Type::String, "name"}, {Type::Object, "parent", "NodeObject"}, {Type::Vec3, "localPosition"}, {Type::Vec3, "localRotation"}}, [](Call& c) {
        Vec3 p = c.GetVec3(3), r = c.GetVec3(4); const float pos[3] = {p.x, p.y, p.z}, rot[3] = {r.x, r.y, r.z};
        c.ReturnNode(TDWorld::instantiatePrefab(c.GetString(0).c_str(), c.GetString(1).c_str(), pos, rot, c.GetNode(2)));
    }, "NodeObject");
    // The prefab keeps the transform it was authored with (its root's alpha:transform), only the parent is set: Unity's Instantiate(prefab, parent).
    ScriptAPI::BindStatic("Scene", "InstantiateChild", Type::Object, {{Type::String, "path"}, {Type::String, "name"}, {Type::Object, "parent", "NodeObject"}}, [](Call& c) {
        c.ReturnNode(TDWorld::instantiatePrefab(c.GetString(0).c_str(), c.GetString(1).c_str(), nullptr, nullptr, c.GetNode(2)));
    }, "NodeObject");
    ScriptAPI::BindStatic("Scene", "NodeCount",  Type::Int,  {},                     [](Call& c) { c.ReturnInt(TDWorld::getNodeCount()); });
    ScriptAPI::BindStatic("Scene", "NodeAt",     Type::Node, {{Type::Int, "i"}},     [](Call& c) { c.ReturnNode(TDWorld::getNodeAt(c.GetInt(0))); });
}

// SceneManager: which scene is loaded, and switching. The loading itself runs on the GL thread one step per frame
// (engine/SceneManager.cpp); a script only asks. mode: 0 = Single (replace everything), 1 = Added (load on top).
// LoadSceneAsync loads one step per frame; LoadScene does the whole load in one frame. The engine draws no loading UI: a script shows
// its own (ui/loading.xml + Loading.gs) and reads IsLoading / LoadProgress / LoadLabel.
// Both return an operation id (0 = unknown scene) for Progress / IsDone. While a Single load runs, scripts are destroyed:
// the calling script's own frame still finishes, but nothing of it runs again.
void registerSceneManager() {
    auto modeOf = [](int m) { return m == 1 ? SceneManager::Mode::Added : SceneManager::Mode::Single; };
    // The scenes are DataObjects (assets/Scenes/*.toml); Scenes.gs looks one up and asks the engine to load its file.
    ScriptAPI::BindStatic("SceneManager", "LoadFile", Type::Int, {{Type::String, "file"}, {Type::String, "screen"}, {Type::String, "name"}, {Type::Int, "mode"}, {Type::Bool, "async"}}, [modeOf](Call& c) {
        SceneManager::SceneDef d; d.file = c.GetString(0); d.screen = c.GetString(1); d.name = c.GetString(2);
        c.ReturnInt(SceneManager::request(d, modeOf(c.GetInt(3)), c.GetBool(4)));
    });
    ScriptAPI::BindStatic("SceneManager", "Progress", Type::Float, {{Type::Int, "op"}}, [](Call& c) { c.ReturnFloat(SceneManager::progress(c.GetInt(0))); });
    ScriptAPI::BindStatic("SceneManager", "IsDone", Type::Bool, {{Type::Int, "op"}}, [](Call& c) { c.ReturnBool(SceneManager::isDone(c.GetInt(0))); });
    ScriptAPI::BindStatic("SceneManager", "ActiveScene", Type::String, {}, [](Call& c) { c.ReturnString(SceneManager::activeScene()); });
    ScriptAPI::BindStatic("SceneManager", "IsLoaded", Type::Bool, {{Type::String, "name"}}, [](Call& c) { c.ReturnBool(SceneManager::isLoaded(c.GetString(0).c_str())); });
    ScriptAPI::BindStatic("SceneManager", "IsLoading", Type::Bool, {}, [](Call& c) { c.ReturnBool(SceneManager::loading()); });
    ScriptAPI::BindStatic("SceneManager", "LoadProgress", Type::Float, {}, [](Call& c) { c.ReturnFloat(SceneManager::loadProgress()); });
    ScriptAPI::BindStatic("SceneManager", "LoadLabel", Type::String, {}, [](Call& c) { c.ReturnString(SceneManager::loadLabel()); });
    ScriptAPI::BindStatic("SceneManager", "Generation", Type::Int, {}, [](Call& c) { c.ReturnInt(SceneManager::generation()); });
}

void registerPhysicsCamera() {
    // Raycast / RaycastAll / SphereCast / BoxCast / CheckSphere / CheckBox / OverlapSphere / OverlapBox / SegmentCast and the
    // Hit*() readers live in Runtime/PhysicsBindings.cpp
    PhysicsBindings::registerAll();
    ParticleBindings::registerAll();         // Particles.Burst(preset, position, direction)

    // ── what Camera.gs needs to run the whole rig (the native CameraScript is gone) ──
    // Push a sphere out of world geometry: true if it was inside something. ClipNormal() = the contact normal.
    ScriptAPI::BindStatic("Physics", "SphereClip", Type::Bool, {{Type::Vec3, "center"}, {Type::Float, "radius"}}, [](Call& c) {
        Vec3 p = c.GetVec3(0);
        TDWorld::Vector3 n(0, 1, 0);
        bool hit = TDWorld::resolveSphereMesh(p.x, p.y, p.z, c.GetFloat(1), &n);
        if (hit) gClipNormal = n;
        c.ReturnBool(hit);
    });
    ScriptAPI::BindStatic("Physics", "ClipNormal", Type::Vec3, {}, [](Call& c) { c.ReturnVec3(sv(gClipNormal)); });
}

// GetComponent<T>() / GetComponents<T>(): the two Node3D members that need the bridge's call context (they hand back
// script instances as well as node views), so they stay string-keyed here; everything else on Node3D is Runtime/Node3DBindings.
// They are declared on Node3D in assets/api/Node3D.gs.
void registerNode() {
    using ScriptAPI::BindNodeMethod;
    // ── Components ───────────────────────────────────────────────────────────
    // GetComponent<T>() / GetComponents<T>()  (NodeScript lowers the type argument to the String):
    //   T = a script class (Camera.gs, Enemy.gs ...)  -> its live instance(s); derived classes count
    //   T = a native class (Character3D, Mesh3D, Collision3D, StaticBody3D, Camera3D, Node3D) -> typed view(s) of the nodes that are one
    // Search order: the calling script's own node first, then the whole scene. The native-class predicates are registered with each class (Runtime/Binding.cpp, bindNodeClass).
    // node.SetParent(p): make this node a child of p (null = a root node again). Its transform is then LOCAL to p.
    BindNodeMethod("SetParent", Type::Void, {{Type::Node, "parent"}}, [](Call& c) { TDWorld::setNodeParent(c.Self(), c.GetNode(0)); });
    BindNodeMethod("GetComponent", Type::Any, {{Type::String, "type"}}, [](Call& c) { ScriptBindings::FindComponentFor(c.Self(), c); });
    // object.AttachComponent<T>() (declared on NodeObject, assets/api/NodeObject.gs): adds a script class to a Node3D at runtime
    // (T = a script class: Health.gs ...) and returns the new instance. Views have their own copy (UIBindings.cpp bindCommon).
    // c.Self() is typed Node3D* but is just the object's address; a Node3D IS a NodeObject, so the cast below is exact.
    ScriptAPI::BindMethod("NodeObject", "AttachComponent", Type::Any, {{Type::String, "type"}}, [](Call& c) {
        ScriptHandle h = ::AttachComponentTo(reinterpret_cast<NodeObject*>(c.Self()), c.GetString(0));
        if (h.isValid()) c.ReturnScript(h);
        else { LOGW("AttachComponent<%s>(): '%s' is not a loaded script class", c.GetString(0).c_str(), c.GetString(0).c_str()); c.ReturnNode(nullptr); }
    });
    BindNodeMethod("GetComponents", Type::Any, {{Type::String, "type"}}, [](Call& c) { ScriptBindings::FindComponentsFor(c.Self(), c); });
}

// ── [Export] fields ─────────────────────────────────────────────────────────
// A script field marked [Export] / [Export("a.b.c")] is filled in when the script is constructed.
// Priority (first hit wins, otherwise the script's own initial value stays):
//   1. <Param> of the scene <Script> on the node the script is attached to
//        "Params": { "walkSpeed": 6 }                     (field name, shared by all scripts on the node)
//        "Params": { "PlayerMover": { "walkSpeed": 6 } }  (scoped to one script class)
//   (there is no global config file: a value that is not a <Param> stays the script's own initial value. Game data lives in DataObject toml files.)
namespace {
enum class TypeKind { Float, Int, Bool, String, Vec3, Other };
TypeKind kindOf(const std::string& t) {
    if (t == "float" || t == "double" || t == "float32" || t == "float64") return TypeKind::Float;
    if (t == "int" || t == "int32" || t == "int16" || t == "short" || t == "long" || t == "int64" ||
        t == "byte" || t == "uint" || t == "uint8" || t == "uint16" || t == "uint32") return TypeKind::Int;
    if (t == "bool" || t == "boolean") return TypeKind::Bool;
    if (t == "String" || t == "string" || t == "cstring") return TypeKind::String;
    if (t == "Vector3") return TypeKind::Vec3;
    return TypeKind::Other;
}
bool fromJson(const mj::Value& v, const std::string& type, ScriptBridge::ExportValue& out) {
    switch (kindOf(type)) {
        case TypeKind::Float:  if (v.t == mj::Type::Num || v.t == mj::Type::Bool) { out.SetFloat((float)v.num()); return true; } return false;
        case TypeKind::Int:    if (v.t == mj::Type::Num || v.t == mj::Type::Bool) { out.SetInt((int)v.num()); return true; } return false;
        case TypeKind::Bool:   if (v.t == mj::Type::Bool || v.t == mj::Type::Num) { out.SetBool(v.bln()); return true; } return false;
        case TypeKind::String:
            if (v.isStr()) { out.SetString(v.s); return true; }
            if (v.isArr()) {                                  // ["a", "b"]: a list of names, handed over joined by commas (the script splits it)
                std::string joined;
                for (size_t i = 0; i < v.a.size(); i++) {
                    if (!v.a[i].isStr()) return false;
                    if (i) joined += ',';
                    joined += v.a[i].s;
                }
                out.SetString(joined);
                return true;
            }
            return false;
        case TypeKind::Vec3:   if (v.isArr() && v.a.size() >= 3) { out.SetVec3((float)v.a[0].num(), (float)v.a[1].num(), (float)v.a[2].num()); return true; } return false;
        default: return false;
    }
}
void registerExports() {
    ScriptBridge::SetExportProvider([](const ScriptBridge::ExportQuery& q, ScriptBridge::ExportValue& out) -> bool {
        if (q.owner) {
            auto it = gNodeParams.find(q.owner->id);
            if (it != gNodeParams.end()) {
                const mj::Value* scoped = it->second.get(q.className.c_str());
                const mj::Value* f = (scoped && scoped->isObj()) ? scoped->get(q.fieldName.c_str()) : nullptr;
                if (!f) f = it->second.get(q.fieldName.c_str());
                if (f && fromJson(*f, q.typeName, out)) return true;
            }
        }
        return false;      // not a <Param>: the field keeps the script's own initial value
    });
}

// Assets.LoadDataObject<T>(name): Unity's ScriptableObject. T is a script class extending DataObject; its [AssetPackets("dir/")] names
// the folder, the file is res://<dir><name>.toml. [Export] fields are filled from the file, then onLoad() runs. Loaded once, then cached.
std::map<std::string, ScriptHandle>& dataCache() { static std::map<std::string, ScriptHandle> m; return m; }
// Prefab references (`Field = Resource("res://X.xml")` on a NodeObject / Node3D field): the prefab is spawned ONCE as an inactive
// template node, and the field holds that node. Scene.Instantiate(field) / InstantiateAt(field, p, r) then clone it, Unity-style.
// A scene change destroys the template nodes, so the data cache is dropped with it (generation check in LoadDataObject).
std::map<std::string, int>& prefabTemplates() { static std::map<std::string, int> m; return m; }
int gDataGeneration = -1;
Node3D* prefabTemplate(const std::string& path) {
    auto& m = prefabTemplates();
    auto it = m.find(path);
    if (it != m.end()) { if (Node3D* n = TDWorld::findNodeById(it->second)) return n; m.erase(it); }
    size_t sl = path.find_last_of('/'), dot = path.find_last_of('.');
    std::string nm = path.substr(sl == std::string::npos ? 0 : sl + 1, dot == std::string::npos || dot < sl ? std::string::npos : dot - (sl == std::string::npos ? 0 : sl + 1));
    const float zero[3] = {0.f, 0.f, 0.f};
    Node3D* n = TDWorld::instantiatePrefab(path.c_str(), nm.c_str(), zero, zero, nullptr);
    if (!n) { LOGW("DataObject: prefab '%s' could not be loaded", path.c_str()); return nullptr; }
    n->SetActive(false);                               // a template: hidden, no collider, scripts paused
    m[path] = n->id;
    return n;
}

// The DataObject files of a class's [AssetPackets] folder (see DataObjectList.h).
const std::vector<std::string>& dataNames(const std::string& cls) { return DataObject_List(ScriptBridge::AssetPacketsOf(cls)); }
void registerAssets() {
    ScriptAPI::BindStatic("Assets", "DataObjectCount", Type::Int, {{Type::String, "type"}}, [](Call& c) { c.ReturnInt((int)dataNames(c.GetString(0)).size()); });
    ScriptAPI::BindStatic("Assets", "DataObjectName", Type::String, {{Type::Int, "index"}, {Type::String, "type"}}, [](Call& c) {
        const auto& n = dataNames(c.GetString(1)); int i = c.GetInt(0);
        c.ReturnString(i >= 0 && i < (int)n.size() ? n[i] : std::string());
    });
    ScriptAPI::BindStatic("Assets", "LoadDataObject", Type::Any, {{Type::String, "name"}, {Type::String, "type"}}, [](Call& c) {
        const std::string name = c.GetString(0), cls = c.GetString(1);
        const std::string key = cls + "/" + name;
        auto& cache = dataCache();
        if (gDataGeneration != SceneManager::generation()) {   // the scene changed: its prefab templates are gone, so reload everything
            for (auto& kv : cache) ScriptBridge::Release(kv.second);
            cache.clear(); prefabTemplates().clear(); gDataGeneration = SceneManager::generation();
        }
        auto hit = cache.find(key);
        if (hit != cache.end()) { if (ScriptBridge::IsValid(hit->second)) { c.ReturnScript(hit->second); return; } cache.erase(hit); }
        if (!ScriptBridge::KnowsScriptClass(cls)) { LOGW("LoadDataObject<%s>: not a loaded script class", cls.c_str()); c.ReturnNode(nullptr); return; }
        const std::string path = "res://" + ScriptBridge::AssetPacketsOf(cls) + name + ".toml";
        std::string text;
        if (!ScriptBridge::ReadAssetText(path.c_str(), text)) { LOGW("LoadDataObject<%s>('%s'): %s not found", cls.c_str(), name.c_str(), path.c_str()); c.ReturnNode(nullptr); return; }
        mtoml::Result r;
        if (!mtoml::parse(text, r)) { LOGW("LoadDataObject<%s>: %s: %s", cls.c_str(), path.c_str(), r.err.c_str()); c.ReturnNode(nullptr); return; }
        std::string blob; for (auto& kv : r.resources) blob += kv.first + "=" + kv.second + "\n";
        // Load order of one data object: the class's own field defaults first, then every key of the toml on top (the toml wins).
        // A key written twice: the LAST one wins (what a later line means as an override). Every key is tracked so a key that matched no
        // [Export] field, and a value of the wrong type, are reported in the log instead of silently leaving the default in place.
        const size_t nKeys = r.root.keys.size();
        std::vector<char> used(nKeys, 0);
        ScriptBridge::ExportProvider values = [&](const ScriptBridge::ExportQuery& q, ScriptBridge::ExportValue& out) -> bool {
            if (q.key == "__asset") { out.SetString(name); return true; }
            if (q.key == "__resources") { out.SetString(blob); return true; }
            const std::string& f = q.key.empty() ? q.fieldName : q.key;
            const mj::Value* v = nullptr;
            for (size_t i = nKeys; i-- > 0;) {
                if (r.root.keys[i] != f) continue;
                if (!v) v = &r.root.vals[i];
                used[i] = 1;
            }
            if (v && v->isStr() && kindOf(q.typeName) == TypeKind::Other) {   // Resource("...") on a NodeObject-typed field: the prefab
                for (auto& kv : r.resources) if (kv.first == f) { Node3D* t = prefabTemplate(kv.second); if (!t) return false; out.SetNode(t); return true; }
            }
            if (!v) return false;                                // not in the toml: the field keeps its declared default
            if (fromJson(*v, q.typeName, out)) return true;
            LOGW("LoadDataObject<%s>('%s'): '%s' does not fit the field type '%s' - the default is kept", cls.c_str(), name.c_str(), f.c_str(), q.typeName.c_str());
            return false;
        };
        ScriptHandle h = ScriptBridge::InstantiateData(cls.c_str(), values);
        for (size_t i = 0; i < nKeys; i++) {
            if (!used[i]) LOGW("LoadDataObject<%s>('%s'): key '%s' matches no [Export] field of %s (names are case-sensitive) - ignored", cls.c_str(), name.c_str(), r.root.keys[i].c_str(), cls.c_str());
        }
        if (!h.isValid()) { c.ReturnNode(nullptr); return; }
        ScriptBridge::SendMessage(h, "onLoad");
        cache[key] = h;
        c.ReturnScript(h);
    });
}
} // namespace

bool gRegistered = false;

} // namespace

namespace ScriptBindings {

void RegisterAll() {
    if (gRegistered) return;
    gRegistered = true;
    registerDebug();
    registerTimeInput();
    registerScene();
    registerSceneManager();
    registerPhysicsCamera();
    registerNode();
    registerExports();
    registerAssets();
    RegisterPlayerAPI();
    RegisterUIAPI();
    RegisterGraphicsAPI();
    RegisterEngineAPI();
}

void SetNodeParams(int nodeId, const mj::Value& params) {
    if (!params.isObj()) { LOGW("Params for node id %d must be a JSON object - ignored", nodeId); return; }
    gNodeParams[nodeId] = params;
}

void ClearNodeParams() { gNodeParams.clear(); }

} // namespace ScriptBindings
