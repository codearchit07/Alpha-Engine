#pragma once
// Runtime/SceneScripts.h  --  attaches the scripts a scene file declares (<Script alpha:src="..."/>) to the nodes the loader spawned.
// The loader (world/) only records them (world/SceneHooks.h); this is the layer that can talk to the VM.
namespace SceneScripts {
// Drains the loader's pending list and adds every script to its node (a script a node already has is skipped: the manifest and a scene
// may both name it). The caller must hold SimLock. Returns the number of scripts attached.
int  attachPending();
// true when the loader recorded scripts that attachPending() has not handled yet (a prefab was instantiated, for example).
bool hasPending();
}
