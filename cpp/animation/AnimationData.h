#pragma once
// =============================================================================
// engine/AnimationData.h — data-driven animation setup (assets/Rigs/<Name>.toml)
// =============================================================================
// A "rig" describes how one kind of skeleton is animated:
//   clips  : which animation files to load onto the character and what to CALL
//            each clip (name), which clip inside the file to use (source =
//            the glTF animation name, "" = the first one), loop and speed.
//            A file may hold a skin AND animations, or animations only —
//            clips are matched to the character's bones BY NAME, so any bone
//            count / order / prefix works as long as the names correspond.
//   states : which clip plays for each game state (Idle, Walk, Sprint, Jump,
//            Shoot, Death, ...). Each state
//            lists candidate clip names; the first one the character actually
//            has is used, so a state can fall back (Idle -> Walk).
// Characters pick a rig through game.data ("rig" in the character template).
// =============================================================================
#include <string>
#include <vector>

namespace Anim3D { struct Animator; }

namespace AnimData {

bool  load(const char* dir);                     // the rig DataObjects of assets/<dir>/ ("Rigs"); one .toml per rig
int   findRig(const char* name);                 // -1 if unknown
int   defaultRig();                              // -1 if none defined
const char* rigName(int rigId);

// Load the rig's clips onto mesh `meshIdx` (once per mesh+rig) and give the node's own Animator the clips + rig id.
// rigName "" = default rig. `label` is only used in warnings (the node's name). Node-free: the node-level entry point is
// TDWorld::applyRigToNode (world/NodeRig.h), which looks the mesh index and the animator up on the node.
void  applyToMesh(int meshIdx, Anim3D::Animator* nodeAnimator, const char* rigName, const char* label);
// Forget which (mesh, rig) pairs were loaded. Mesh indices start from 0 again after every scene unload, so a stale pair would make the
// next scene skip loading the clips of a (new) mesh that happens to get the same index: the character stays in its T-pose.
void  forgetApplied();

// Candidate clip names for a game state in a rig (nullptr if the rig doesn't
// define that state — callers then use their built-in names).
const std::vector<std::string>* stateClips(int rigId, const char* state);

} // namespace AnimData
