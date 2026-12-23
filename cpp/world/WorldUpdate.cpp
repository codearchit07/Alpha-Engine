// =============================================================================
// world/WorldUpdate.cpp  -  update() (fixed-step accumulator), fixedUpdate() (the simulation step), destroy(), interpolation control
// (split out of the old world/*.cpp; shared state: WorldInternal.h, public API: World.h)
// =============================================================================
#include "world/WorldInternal.h"
#include "world/SceneHooks.h"
#include "animation/AnimationData.h"

namespace TDWorld {
// One fixed step of the NATIVE simulation. Runs AFTER the scripts' OnMove / FixedUpdate (see app/AndroidEntry.cpp), so
// it sees where they moved things:
//   1. rigidbodies: forces, gravity, damping, bounce / slide against the world (world/RigidBodies.cpp)
//   2. every collider follows its node (world position through the parent chain, scale, owner)
//   3. contact + trigger events: OnCollision* / OnTrigger* are raised for the scripts (world/ContactEvents.cpp)
// There is no bullet simulation here: bullets are Node3Ds driven by Bullet.gs.
void fixedUpdate()
{
    const float dt = FIXED_TIMESTEP;

    moveByVelocity(dt);
    simulateRigidBodies(dt);

    // Collider structs hold a copy of the node's world state: without this sync every geometric test would use stale
    // positions. O(nodes), cheap.
    for (int ni = 0; ni < gNodeCount; ni++) {
        Node3D* n = gNodes[ni];
        Collision3D* nc = as<Collision3D>(n);
        if (!nc || !nc->hasCollider) continue;
        nc->collider.owner      = n;
        nc->collider.worldPos   = n->GetWorldPosition3D();
        nc->collider.worldScale = Vector3(n->transform.scale.x, n->transform.scale.y, n->transform.scale.z);
    }

    updateContactEvents(dt);
}

// =============================================================================
// update — advance accumulator, run correct number of fixed steps
// =============================================================================
void update(float dt)
{
    auto& acc=GetFixedUpdateAccumulator();
    int steps=acc.Advance(dt);
    for (int i=0;i<steps;i++) fixedUpdate();

    // (aim assist now lives in AimAssist.gs — nothing native moves the camera toward targets)

}

// =============================================================================
// destroy
// =============================================================================
void destroy()
{
    API_destroy();   // frees all meshes, textures, VBOs, skydome, batch
    gMeshCount=0; AnimData::forgetApplied(); for (int i=0;i<gNodeCount;i++) gRetiredNodes.push_back(gNodes[i]); gNodeCount=0; gPlayerNode=nullptr;
    gCameraCount=0; gActiveCam=nullptr; gCameraNode=nullptr;
    gJustJumped=false;
    gMoveInputDirty=false;
    gMoveCallback=nullptr;
    gJumpCallback=nullptr;
    
    GetCollisionWorld().Clear();
    GetFixedUpdateAccumulator().Reset();
}


// =============================================================================
// unloadScene - leave the current scene (SceneManager, mode Single). Everything destroy() clears, EXCEPT the renderer: the
// shader programs and the shared textures stay, so the next loadScene() can run straight away.
// The nodes are not freed (gRetiredNodes): a script or a native table may still hold a pointer to one for a frame.
// =============================================================================
void unloadScene()
{
    API_unloadScene();   // meshes, textures, skeletons, batch, skybox
    EngineSettings_beginScene();   // the next scene starts from the engine_config.toml look (its own <Environment> is applied on load)
    gMeshCount=0; AnimData::forgetApplied(); for (int i=0;i<gNodeCount;i++) gRetiredNodes.push_back(gNodes[i]); gNodeCount=0; gPlayerNode=nullptr;
    gCameraCount=0; gActiveCam=nullptr; gCameraNode=nullptr;
    gJustJumped=false;
    gMoveInputDirty=false;
    gMoveCallback=nullptr;
    gJumpCallback=nullptr;

    InvalidateWorldTriCache();       // the static-collision triangles of the old scene must not outlive it (ghost walls in the next scene)
    clearSceneLoaderState();         // node-id keyed tables: ids are reused, a stale entry would bind to a node of the next scene
    clearPendingMeshLoads();
    resetContactEvents();
    GetCollisionWorld().Clear();
    GetFixedUpdateAccumulator().Reset();
}

}  // namespace TDWorld

namespace TDWorld {


}  // namespace TDWorld

