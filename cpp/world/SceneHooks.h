#pragma once
// world/SceneHooks.h  --  what the scene loader hands to the layers ABOVE world/ (they cannot be called from here: world/ must not
// depend on Runtime/ or view/). The Entry layer drains these right after a scene (or prefab) was spawned.
#include <string>
#include <utility>
#include <vector>

struct Node3D;

namespace TDWorld {

struct SceneScriptRef { int nodeId = -1; std::string script; std::vector<std::pair<std::string, std::string>> params; };   // a <Script> to attach
struct SceneUiRef     { int nodeId = -1; std::string name, canvas; bool show = false; int sortOrder = 0; bool worldSpace = false; std::string inlineXml; bool overlay = false, persistent = false; };           // <UI alpha:ui>: a canvas file (assets-relative) hosted by a node

void drainSceneScripts(std::vector<SceneScriptRef>& out);
void drainSceneUi(std::vector<SceneUiRef>& out);
// Single-mode unload: forget everything the unloaded scene queued or remembered by node id (ids are reused by the next scene).
void clearSceneLoaderState();      // world/SceneLoader.cpp: pending scripts / UI
void clearPendingMeshLoads();      // world/NodeRegistry.cpp: mesh loads a script requested for nodes of the old scene
void resetContactEvents();         // world/ContactEvents.cpp: the touching-pairs table (it holds the old scene's nodes)
bool hasPendingSceneScripts();
// Spawns a prefab file (see world/SceneParseV2.h) at run time. `parent` may be null. Returns the instance root or nullptr.
// rotDeg / pos may be null (= the prefab's own values). Script attachment for the new nodes is done by draining drainSceneScripts().
Node3D* instantiatePrefab(const char* assetPath, const char* name, const float* pos, const float* rotDeg, Node3D* parent);

} // namespace TDWorld
