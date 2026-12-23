#pragma once
// =============================================================================
// Runtime/ScriptBindings.h — the engine's built-in scripting API (VM-free)
// =============================================================================
// Registers what scripts can see of the engine: Debug, Time, Input, Scene,
// Physics, Camera, and the Node3D / Character3D / Mesh3D / StaticBody3D script
// classes. Written against plain engine types + Runtime/ScriptAPI.h only — no
// gs_*.h, no VM types — so it is untouched by any VM upgrade, and growing the
// script API is a matter of adding ScriptAPI::Bind*() calls here or anywhere
// else in the engine (game code can register its own before ScriptCatalog::Compile).
// =============================================================================

#include "foundation/MiniJson.h"

namespace ScriptAPI { class Call; }
struct NodeObject;

namespace ScriptBindings {

// GetComponent<T>() / GetComponents<T>() for any NodeObject (a Node3D or a View). Used by the Node3D and the view bindings.
void FindComponentFor (NodeObject* obj, ScriptAPI::Call& c);
void FindComponentsFor(NodeObject* obj, ScriptAPI::Call& c);

// Idempotent. ScriptCatalog::Compile() calls it; call it earlier yourself if you
// want to add game-specific bindings AFTER the built-ins (later Bind* of the
// same class::name replaces the built-in).
void RegisterAll();

// GetComponent<T>("id") + typed UI view handles (Button, TextView, Switch, Slider, ...). Defined in UIBindings.cpp.
void RegisterUIAPI();


// Graphics.* (bloom, vignette, grain, exposure, fog ...). Defined in GraphicsBindings.cpp.
void RegisterGraphicsAPI();
void RegisterEngineAPI();                 // Engine.GetFloat / SetBool ... (EngineBindings.cpp)

// Per-node values for a script's [Export] fields, from scripts.json:
//   "Crate": { "Scripts": ["Spinner.gs"], "Params": { "degreesPerSecond": 45, "axis": [0,1,0] } }
//   (or scoped to one script class:  "Params": { "Spinner": { "degreesPerSecond": 45 } })
// Called by SceneScripts::attachPending(); re-calling for a node replaces its params. The script just
// declares  [Export] float degreesPerSecond = 90.0;  — see registerExports() for the lookup order.
void SetNodeParams(int nodeId, const mj::Value& paramsObject);
// Forget every node's params (a scene was unloaded: node ids are handed out again by the next scene).
void ClearNodeParams();

// ── Player controller support (PlayerBindings.cpp) ──────────────────────────
// Native callers (enemies, UI, debug actions) talk to the GScript player through a
// mailbox that PlayerMover.gs drains every fixed tick.
void RegisterPlayerAPI();                 // called from RegisterAll()

// Feed player input to scripts (call from the same place PlayerScript gets it).

} // namespace ScriptBindings
