#pragma once
// =============================================================================
// ScriptComponent.h — ONE GScript (.gs) script attached to a NodeObject
// =============================================================================
// A ScriptComponent is a NodeScript (see NodeScript.h/ScriptSystem.h) that owns EXACTLY ONE script instance and forwards the
// lifecycle (Awake/Start/Update/FixedUpdate/LateUpdate/OnDestroy, OnMove, collision and trigger events) into it through
// ScriptBridge. It never touches the VM directly — that isolation is the whole point of the bridge.
//
// A NodeObject (a Node3D or a View) has as many ScriptComponents as it has scripts: one <Script> element, one AddScript(),
// one AttachComponent<T>() each. They run in the order they were attached.
//
//   ScriptComponent* sc = AddScriptComponent(node, "res://scripts/PlayerMover.gs");   // a new component with that script
//   ScriptComponent* hp = AddScriptComponentClass(node, "Health");                    // by class name (AttachComponent<Health>())
//   node->GetScriptComponent();        // the first one      node->GetScriptComponents();   // all of them
// Or declare <Script alpha:src="..."/> in the scene file (world/SceneParseV2.h): one component per element.
// =============================================================================
#include "NodeScript.h"
#include "ScriptSystem.h"
#include "world/World.h"
#include "ScriptBridge.h"
#include <string>
#include <vector>

namespace TDWorld {

class ScriptComponent : public NodeScript {
public:
    // Binds `handle` (an instance already made by ScriptBridge for this component's object) to the component. Once only.
    // Done by AddScriptComponent*(); `name` is what the scene / AddScript gave (file or class), kept for lookups and clones.
    void Adopt(const std::string& name, ScriptHandle h) {
        scriptName = name;
        handle     = h;
        if (node) node->noBatch = true;   // a script may move this node at runtime -> keep it out of the static batch (before bakeBatch())
        if (awakenedOnce) ScriptBridge::CallAwake(h);   // caught up on the spot when the rest already went through them
        if (startedOnce)  ScriptBridge::CallStart(h);
    }

    bool                HasScript()  const { return handle.isValid(); }
    ScriptHandle        Handle()     const { return handle; }
    const std::string&  ScriptName() const { return scriptName; }   // as given: "res://scripts/Health.gs" or "Health"

    void Awake() override {
        awakenedOnce = true;
        ScriptBridge::CallAwake(handle);
    }
    void Start() override {
        startedOnce = true;
        ScriptBridge::CallStart(handle);
        PushToBody(false);    // seed the render snapshots at the (possibly script-set) spawn pose
    }
    // `transform` (NodeScript::transform) IS node->transform — a pointer to the node's own Transform, not a synced copy — so a
    // GScript move (transform.Position = ...) and a native move write the same memory and nothing is copied back and forth.
    void Update(float dt) override      { ScriptBridge::CallUpdate(handle, dt);      PushToBody(false); }
    void FixedUpdate(float dt) override { ScriptBridge::CallFixedUpdate(handle, dt); PushToBody(true);  }
    void LateUpdate(float dt) override  { ScriptBridge::CallLateUpdate(handle, dt);  PushToBody(false); }
    void OnDestroy() override {
        if (!handle.isValid()) return;
        ScriptBridge::CallDestroy(handle);
        ScriptBridge::Release(handle);
        handle = kInvalidScriptHandle;
    }

    // OnMove() / collision / trigger forwarding -> script methods OnMove(), OnCollisionEnter(CollisionInfo c), ... .
    // The engine raises them: OnMove from ScriptSystem::Move (each fixed step, before FixedUpdate), the contact events
    // from world/ContactEvents.cpp (through ScriptSystem::FireCollision* / FireTrigger*).
    void OnMove(float) override { ScriptBridge::CallMove(handle); PushToBody(true); }
    void OnCollisionEnter(const CollisionInfo& c) override { Contact(ScriptBridge::ContactEvent::CollisionEnter, c); }
    void OnCollisionStay (const CollisionInfo& c) override { Contact(ScriptBridge::ContactEvent::CollisionStay,  c); }
    void OnCollisionExit (const CollisionInfo& c) override { Contact(ScriptBridge::ContactEvent::CollisionExit,  c); }
    void OnTriggerEnter  (const CollisionInfo& c) override { Contact(ScriptBridge::ContactEvent::TriggerEnter, c); }
    void OnTriggerStay   (const CollisionInfo& c) override { Contact(ScriptBridge::ContactEvent::TriggerStay,  c); }
    void OnTriggerExit   (const CollisionInfo& c) override { Contact(ScriptBridge::ContactEvent::TriggerExit,  c); }

    // Calls a zero-argument method by name on the script if it has it (Unity SendMessage). True = it ran.
    bool SendMessage(const char* method) { return ScriptBridge::SendMessage(handle, method); }

private:
    void Contact(ScriptBridge::ContactEvent ev, const CollisionInfo& info) {
        ScriptBridge::CallContact(handle, ev, info);
        PushToBody(true);
    }
    // THE RENDERER DOES NOT READ node->transform directly. It draws from
    // node->body.GetRenderPosition()/GetRenderRotation(), i.e. the body's
    // previous/current state snapshots. A script that sets Position/Rotation only
    // edits node->transform, so the logic changed but the picture never did.
    // Publish the node's transform to the body whenever a script changed it.
    //   fixedStep=true  -> CommitState (keeps interpolation between 50 Hz steps)
    //   fixedStep=false -> snap both snapshots (per-frame change, nothing to lerp)
    void PushToBody(bool fixedStep) {
        if (!node) return;
        Collision3D* col = as<Collision3D>(node);   // only a collidable node has a physics body to keep in step
        if (!col) return;
        TDWorld::Vector3 p = node->transform.position;
        TDWorld::Vector3 r = node->transform.rotation;
        if (fixedStep) {
            // Commit EVERY fixed step, even when nothing moved: CommitState() shifts
            // current -> previous, so a node that just stopped settles to prev == cur.
            // Skipping the commit would leave prev != cur and the renderer would keep
            // lerping between two stale poses (visible jitter while standing still).
            col->body.CommitState(p, r);
            return;
        }
        const auto& cur = col->body.currentState;
        if (cur.position.x == p.x && cur.position.y == p.y && cur.position.z == p.z &&
            cur.rotation.x == r.x && cur.rotation.y == r.y && cur.rotation.z == r.z) return;
        col->body.InitState(p, r);   // per-frame change (Update/LateUpdate): snap, nothing to lerp
    }
    ScriptHandle handle = kInvalidScriptHandle;
    std::string  scriptName;
    bool awakenedOnce = false;
    bool startedOnce  = false;
};

} // namespace TDWorld

// ── Node3D::GetScriptComponent() ────────────────────────────────────────────
// Declared in world/World.h (forward-declares ScriptComponent), defined here —
// same "declare in Node3D, define once both Node3D and ScriptSystem are
// visible" trick ScriptSystem.h already uses for NodeScript::GetName()/
// GetId() at its own bottom. Deliberately NOT a member field on Node3D
// itself: Node3D is the engine's hot-path array (gNodes[MAX_NODES], read/
// written by rendering/physics/animation every frame — see its own header
// comment in world/World.h) and every node paying for an unused
// std::vector<Entry> would be exactly the kind of "extra copy that can go
// stale/bloat the hot struct" the rest of Node3D deliberately avoids. This
// reads as "the node has a ScriptComponent" from the call site either way.
inline TDWorld::ScriptComponent* NodeObject::GetScriptComponent() const {      // the first component (an object can have several)
    return ScriptSystem::GetScript<TDWorld::ScriptComponent>(const_cast<NodeObject*>(this));
}

// ── Many components per object ──────────────────────────────────────────────────────────────────────────────
// All the ScriptComponents of an object, in attach order.
inline std::vector<TDWorld::ScriptComponent*> NodeObject::GetScriptComponents() const {
    return ScriptSystem::GetScripts<TDWorld::ScriptComponent>(const_cast<NodeObject*>(this));
}

// A NEW ScriptComponent on `o` running the script `fileOrClass` ("res://scripts/Health.gs" or "Health"). nullptr (and nothing attached)
// when the script cannot be created. Awake/Start catch up on the spot when the object already went through them, else with the next pass.
inline TDWorld::ScriptComponent* AddScriptComponent(NodeObject* o, const std::string& fileOrClass) {
    if (!o) return nullptr;
    const bool isFile = fileOrClass.find('/') != std::string::npos || fileOrClass.find('.') != std::string::npos;
    ScriptHandle h = isFile ? ScriptBridge::Instantiate(fileOrClass.c_str(), o) : ScriptBridge::InstantiateClass(fileOrClass.c_str(), o);
    if (!h.isValid()) return nullptr;                          // the bridge already logged why; no empty component is left behind
    TDWorld::ScriptComponent* sc = ScriptSystem::Attach<TDWorld::ScriptComponent>(o);
    sc->Adopt(fileOrClass, h);
    return sc;
}

// Does `o` already run this script (same name as it was added with)? Used so a scene never attaches one script twice.
inline bool HasScriptComponent(const NodeObject* o, const std::string& fileOrClass) {
    for (TDWorld::ScriptComponent* sc : o->GetScriptComponents()) if (sc->ScriptName() == fileOrClass) return true;
    return false;
}

// AttachComponent<T>(): a new instance of the script class `cls` on `o`, in a component of its own. Invalid handle = failed.
inline ScriptHandle AttachComponentTo(NodeObject* o, const std::string& cls) {
    if (!o || !ScriptBridge::KnowsScriptClass(cls)) return kInvalidScriptHandle;   // not a loaded script class (the binding logs it)
    TDWorld::ScriptComponent* sc = AddScriptComponent(o, cls);
    return sc ? sc->Handle() : kInvalidScriptHandle;
}
