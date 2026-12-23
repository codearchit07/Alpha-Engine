#pragma once
// =============================================================================
// ScriptSystem.h  —  Script registry + lifecycle driver  (TDWorld)
// =============================================================================
//
// Drives all NodeScript instances attached to Node3D objects in the scene.
// Mirrors Unity's internal MonoBehaviour scheduling exactly.
//
// USAGE IN app/AndroidEntry.cpp  (one-time setup):
//   #include "ScriptSystem.h"
//   // After loadScene():
//   ScriptSystem::Attach(TDWorld::findNode("Player"), new PlayerScript());
//   ScriptSystem::Attach(TDWorld::findNode("Enemy1"), new MyScript());
//   ScriptSystem::AwakeAll();
//   ScriptSystem::StartAll();   // or let Update() call it lazily (see below)
//
// USAGE IN game loop:
//   ScriptSystem::FixedUpdate(FIXED_TIMESTEP);   // inside fixedUpdate()
//   ScriptSystem::Update(dt);
//   ScriptSystem::LateUpdate(dt);
//
// ACCESS BY NAME OR ID:
//   PlayerScript* ps = ScriptSystem::GetScript<PlayerScript>("Player");
//   MyScript*  s = ScriptSystem::GetScript<MyScript>(3);   // by id
//
// NODE TRANSFORM API (used inside scripts):
//   transform->position = Vector3(0, 2, -5);
//   transform->rotation.y += 90.f;
//   transform->Translate(transform->Forward() * speed * dt);
//   transform->LookAt(enemyPos);
//   // `transform` IS node->transform (same memory), so the change is live immediately.
// =============================================================================

#include "NodeScript.h"
#include "nodes/Transform.h"
#include "world/World.h"
#include <deque>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace TDWorld { struct CollisionInfo; }

// ─────────────────────────────────────────────────────────────────────────────
// ScriptSystem  —  singleton
// ─────────────────────────────────────────────────────────────────────────────
class ScriptSystem {
public:
    // ── Per-entry record ──────────────────────────────────────────────────────
    struct Entry {
        NodeObject*                       object = nullptr;   // what the script is attached to: a Node3D or a View
        Node3D*                           node   = nullptr;   // the same as a Node3D (null for a View)
        std::unique_ptr<TDWorld::NodeScript> script;
        bool awaked  = false;
        bool started = false;
        bool persistent = false;                          // survives DestroyAll() (a Single scene load) and keeps updating while a scene loads
    };

    // ── Attach a script to a node ─────────────────────────────────────────────
    // Ownership of the raw pointer is transferred.
    // Returns the script pointer for convenience.
    static TDWorld::NodeScript* Attach(NodeObject* object, TDWorld::NodeScript* script) {
        if (!object || !script) return script;
        Node3D* node = asObject<Node3D>(object);
        // emplace_back on std::deque never invalidates pointers to existing
        // Entry objects OR their heap-allocated Transform, so the pointer
        // handed to the script stays valid regardless of later Attach/Detach
        // calls (see Entry::transform comment above).
        _get().entries.emplace_back();
        Entry& e = _get().entries.back();
        e.object = object;
        e.node   = node;
        e.script.reset(script);
        // The script's `transform` IS the node's own Transform (single source of truth —
        // no per-script copy, no sync). gNodes[] never moves, so the pointer is stable.
        script->object    = object;
        script->node      = node;
        if (node) {                          // a View has no Transform
            node->transform.parent = nullptr;   // hierarchy is never used by scripts (see nodes/Transform.h)
            script->transform = &node->transform;
        }
        return script;
    }

    // Typed attach (creates script inline)
    template<typename T, typename... Args>
    static T* Attach(NodeObject* object, Args&&... args) {
        T* s = new T(std::forward<Args>(args)...);
        Attach(object, s);
        return s;
    }

    // ── Detach by node ────────────────────────────────────────────────────────
    static void Detach(NodeObject* object) {
        auto& v = _get().entries;
        for (auto it = v.begin(); it != v.end(); ++it) {
            if (it->object == object) {
                it->script->OnDestroy();
                v.erase(it);
                return;
            }
        }
    }

    // Every script of the object goes (OnDestroy first): used when the object itself is about to be destroyed (a view of a canvas).
    static void DetachAll(NodeObject* object) {
        auto& v = _get().entries;
        for (size_t i = 0; i < v.size();) {
            if (v[i].object == object) { if (v[i].script) v[i].script->OnDestroy(); v.erase(v.begin() + i); }
            else i++;
        }
    }

    // ── Lifecycle drivers ─────────────────────────────────────────────────────
    static void AwakeAll() {
        for (size_t _i = 0; _i < _get().entries.size(); _i++) {   // indexed: a script may AttachComponent<T>() in Awake/Start, which grows `entries`
            auto& e = _get().entries[_i];
            if (!e.script) continue;
            if (!e.awaked) {
                e.awaked = true;
                e.script->started = false;
                // Re-wire transform pointer (belt-and-suspenders)
                e.script->object    = e.object;
                e.script->node      = e.node;
                if (e.node) {
                    e.script->transform = &e.node->transform;
                    e.node->transform.parent = nullptr;
                }
                if (e.script->enabled) {
                    e.script->OnEnable();
                    e.script->Awake();
                }
            }
        }
    }

    static void StartAll() {
        for (size_t _i = 0; _i < _get().entries.size(); _i++) {   // indexed: a script may AttachComponent<T>() in Awake/Start, which grows `entries`
            auto& e = _get().entries[_i];
            if (e.awaked && !e.started && e.script->enabled) {
                e.started = true;
                e.script->started = true;
                e.script->Start();
            }
        }
    }

    // Call from fixedUpdate()
    // The loops below index `entries` (a std::deque: push_back keeps references valid) instead of using iterators, because a
    // script may Scene.Instantiate() while it runs, which attaches a script component and grows `entries`.
    static void FixedUpdate(float dt) {
        auto& inst = _get();
        for (size_t i = 0, n = inst.entries.size(); i < n; i++) {
            auto& e = inst.entries[i];
            if (!e.script->enabled || (e.object && !e.object->IsActive())) continue;
            _lazyStart(e);
            e.script->FixedUpdate(dt);
        }
    }

    // Call from the fixed step BEFORE FixedUpdate: every script's OnMove() (where it calls MoveAndSlide)
    static void Move(float dt) {
        auto& inst = _get();
        for (size_t i = 0, n = inst.entries.size(); i < n; i++) {
            auto& e = inst.entries[i];
            if (!e.script->enabled || (e.object && !e.object->IsActive())) continue;
            _lazyStart(e);
            e.script->OnMove(dt);
        }
    }

    // Call from update(dt)
    static void Update(float dt) {
        auto& inst = _get();
        for (size_t i = 0, n = inst.entries.size(); i < n; i++) {
            auto& e = inst.entries[i];
            if (!e.script->enabled || (e.object && !e.object->IsActive())) continue;
            _lazyStart(e);
            e.script->Update(dt);
        }
    }

    // Call from lateUpdate(dt)
    static void LateUpdate(float dt) {
        auto& inst = _get();
        for (size_t i = 0, n = inst.entries.size(); i < n; i++) {
            auto& e = inst.entries[i];
            if (!e.script->enabled || (e.object && !e.object->IsActive())) continue;
            e.script->LateUpdate(dt);
        }
    }

    // ── Fire collision callbacks ──────────────────────────────────────────────
    static void FireCollisionEnter(Node3D* node, const TDWorld::CollisionInfo& col) {
        if (auto* s = _findScript(node)) s->OnCollisionEnter(col);
    }
    static void FireCollisionStay(Node3D* node, const TDWorld::CollisionInfo& col) {
        if (auto* s = _findScript(node)) s->OnCollisionStay(col);
    }
    static void FireCollisionExit(Node3D* node, const TDWorld::CollisionInfo& col) {
        if (auto* s = _findScript(node)) s->OnCollisionExit(col);
    }
    static void FireTriggerEnter(Node3D* node, const TDWorld::CollisionInfo& other) {
        if (auto* s = _findScript(node)) s->OnTriggerEnter(other);
    }
    static void FireTriggerStay(Node3D* node, const TDWorld::CollisionInfo& other) {
        if (auto* s = _findScript(node)) s->OnTriggerStay(other);
    }
    static void FireTriggerExit(Node3D* node, const TDWorld::CollisionInfo& other) {
        if (auto* s = _findScript(node)) s->OnTriggerExit(other);
    }

    // ── Destroy all (call from onDestroy) ─────────────────────────────────────
    static void DestroyAll(bool includePersistent = false) {   // true only at shutdown
        auto& v = _get().entries;
        for (auto& e : v) {
            if (e.script && (includePersistent || !e.persistent)) {
                e.script->OnDestroy();
                // Null out back-pointers so any dangling script references
                // can detect they are dead instead of accessing freed memory.
                e.script->transform = nullptr;
                e.script->node      = nullptr;
                e.script->object    = nullptr;
                e.script->enabled   = false;
            }
        }
        for (size_t i = 0; i < v.size();) { if (includePersistent || !v[i].persistent) v.erase(v.begin() + i); else i++; }
    }

    // Every script of the object outlives scene loads (the view scripts of a persistent canvas: the loading screen).
    static void MarkPersistent(NodeObject* object) {
        for (auto& e : _get().entries) if (e.object == object) e.persistent = true;
    }

    // While a scene loads only the persistent scripts run (the world is half built): awake, start and update them.
    static void UpdatePersistent(float dt) {
        auto& inst = _get();
        for (size_t i = 0, n = inst.entries.size(); i < n; i++) {
            auto& e = inst.entries[i];
            if (!e.persistent || !e.script) continue;
            if (!e.awaked)  { e.awaked = true; e.script->started = false; if (e.script->enabled) { e.script->OnEnable(); e.script->Awake(); } }
            if (e.awaked && !e.started && e.script->enabled) { e.started = true; e.script->started = true; e.script->Start(); }
            if (!e.script->enabled || (e.object && !e.object->IsActive())) continue;
            e.script->Update(dt);
        }
    }

    // ── Script accessors ──────────────────────────────────────────────────────
    // Get script attached to node by name (returns nullptr if not found or wrong type)
    template<typename T>
    static T* GetScript(const char* nodeName) {
        Node3D* n = TDWorld::findNode(nodeName);
        if (!n) return nullptr;
        return GetScript<T>(n);
    }

    // Get by node id
    template<typename T>
    static T* GetScript(int nodeId) {
        Node3D* n = TDWorld::findNodeById(nodeId);
        if (!n) return nullptr;
        return GetScript<T>(n);
    }

    // Get by node pointer
    // The first script of type T attached to the object (a node may carry several NodeScripts: all of them are searched).
    template<typename T>
    static T* GetScript(NodeObject* object) {
        for (auto& e : _get().entries)
            if (e.object == object)
                if (T* t = dynamic_cast<T*>(e.script.get())) return t;
        return nullptr;
    }

    // Every script of type T attached to the object, in attach order (an object may carry many components).
    template<typename T>
    static std::vector<T*> GetScripts(NodeObject* object) {
        std::vector<T*> out;
        for (auto& e : _get().entries)
            if (e.object == object)
                if (T* t = dynamic_cast<T*>(e.script.get())) out.push_back(t);
        return out;
    }

    // Get Transform for node (null if no script attached)
    static TDWorld::Transform* GetTransform(Node3D* node) {
        for (auto& e : _get().entries)
            if (e.node == node) return &e.node->transform;
        return nullptr;
    }
    static TDWorld::Transform* GetTransform(const char* nodeName) {
        Node3D* n = TDWorld::findNode(nodeName);
        return n ? GetTransform(n) : nullptr;
    }

private:
    // IMPORTANT: std::deque is used here, NOT std::vector.
    // Reason: std::vector::emplace_back() can reallocate and move every
    // existing Entry to new memory; std::deque never does that on
    // push/emplace_back, so Entry* addresses are stable across Attach() calls.
    //
    // That guarantee does NOT cover Entry::transform's *address* by itself —
    // erase() from the middle of a deque (see Detach()) can still relocate
    // other Entry objects. That's why Entry::transform is a
    // std::unique_ptr<Transform> (heap-allocated) rather than an embedded
    // value: the Transform's address stays valid even if the Entry that
    // owns the unique_ptr gets moved around by a later erase().
    std::deque<Entry> entries;

    static ScriptSystem& _get() { static ScriptSystem g; return g; }

    static void _lazyStart(Entry& e) {
        if (!e.awaked) {
            e.awaked = true;
            e.script->OnEnable();
            e.script->Awake();
        }
        if (!e.started) {
            e.started = true;
            e.script->started = true;
            e.script->Start();
        }
    }

    static TDWorld::NodeScript* _findScript(NodeObject* object) {
        for (auto& e : _get().entries)
            if (e.object == object) return e.script.get();
        return nullptr;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// NodeScript inline implementations that need Node3D definition
// ─────────────────────────────────────────────────────────────────────────────
namespace TDWorld {
inline const char* NodeScript::GetName() const { return object ? object->GetName() : ""; }
inline int         NodeScript::GetId()   const { return node ? node->id   : -1; }
} // namespace TDWorld
