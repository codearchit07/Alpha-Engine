#pragma once
// =============================================================================
// NodeScript.h  —  Base class for per-Node3D behaviour scripts  (TDWorld)
// =============================================================================
//
// This is the equivalent of Unity's MonoBehaviour for Node3D objects.
//
// HOW TO USE:
//   1. Create a new .h/.cpp pair for each object script, e.g. PlayerScript.h
//   2. Inherit from NodeScript
//   3. Override only the lifecycle methods you need
//   4. Register it in app/AndroidEntry.cpp (or logic.cpp) via:
//        ScriptSystem::Attach(node, new PlayerScript());
//
// LIFECYCLE ORDER (matches Unity exactly):
//   Awake()          — called once right after script is attached
//   OnEnable()       — called when node becomes active
//   Start()          — called once on the first frame the script is active
//   FixedUpdate(dt)  — called N times per frame at FIXED_TIMESTEP (physics)
//   Update(dt)       — called once per render frame
//   LateUpdate(dt)   — called after all Update()s (camera follow, etc.)
//   OnDisable()      — called when node is deactivated
//   OnDestroy()      — called when node or script is removed
//
// COLLISION CALLBACKS (called by ScriptSystem when physics detects contact):
//   OnCollisionEnter(other)
//   OnCollisionStay (other)
//   OnCollisionExit (other)
//   OnTriggerEnter  (other)
//   OnTriggerStay   (other)
//   OnTriggerExit   (other)
//
// TRANSFORM ACCESS:
//   transform->position.x = 5.f;
//   transform->rotation.y += 90.f;
//   transform->Translate(Vector3::Forward());
//   transform->LookAt(other->position);
//
// NODE ACCESS (name / id / hp / etc.):
//   node->name
//   node->id
//   charHealth(node)   // was: node->hp — see nodes/Nodes.h's migration note
//   TDWorld::findNode("Enemy1")
//   TDWorld::findNodeById(3)
// =============================================================================

#include "foundation/NodeObject.h"
#include "math/Vectors.h"
#include "nodes/Transform.h"
#include "world/Collider.h"   // TDWorld::CollisionInfo
#include <string>

// Forward-declared to avoid including the full world/World.h here
struct Node3D;

namespace TDWorld {

// ─────────────────────────────────────────────────────────────────────────────
// CollisionInfo  — passed to OnCollisionEnter/Stay/Exit callbacks
// ─────────────────────────────────────────────────────────────────────────────

// ─────────────────────────────────────────────────────────────────────────────
// NodeScript  — base class (MonoBehaviour equivalent)
// ─────────────────────────────────────────────────────────────────────────────
class NodeScript {
public:
    // Set automatically by ScriptSystem::Attach()
    NodeObject* object  = nullptr;   // the owning object: a Node3D or a View (Unity: gameObject)
    Node3D*   node      = nullptr;   // the same object as a Node3D, null when it is a View (no 3D transform then)
    Transform* transform = nullptr;  // shortcut to node's transform (null for a View)

    bool      enabled   = true;      // if false, Update/FixedUpdate not called
    bool      started   = false;     // set true after Start() fires

    virtual ~NodeScript() = default;

    // ── Lifecycle ─────────────────────────────────────────────────────────────
    virtual void Awake        ()          {}   // once, immediately on Attach
    virtual void OnEnable     ()          {}   // when enabled becomes true
    virtual void Start        ()          {}   // once, first active frame
    virtual void OnMove       (float dt)  {}   // fixed step, BEFORE FixedUpdate: where a script calls MoveAndSlide
    virtual void FixedUpdate  (float dt)  {}   // fixed-step physics
    virtual void Update       (float dt)  {}   // every render frame
    virtual void LateUpdate   (float dt)  {}   // after all Updates
    virtual void OnDisable    ()          {}   // when enabled becomes false
    virtual void OnDestroy    ()          {}   // on removal / engine shutdown

    // ── Collision callbacks ───────────────────────────────────────────────────
    virtual void OnCollisionEnter(const CollisionInfo& col) {}
    virtual void OnCollisionStay (const CollisionInfo& col) {}
    virtual void OnCollisionExit (const CollisionInfo& col) {}
    virtual void OnTriggerEnter  (const CollisionInfo& other) {}
    virtual void OnTriggerStay   (const CollisionInfo& other) {}
    virtual void OnTriggerExit   (const CollisionInfo& other) {}

    // ── Enable / disable helpers ──────────────────────────────────────────────
    void Enable()  { if (!enabled) { enabled = true;  OnEnable();  } }
    void Disable() { if (enabled)  { enabled = false; OnDisable(); } }

    // ── Convenience: access node name (safe even before Start) ───────────────
    const char* GetName() const;   // implemented in ScriptSystem.cpp
    int         GetId()   const;
};

} // namespace TDWorld
