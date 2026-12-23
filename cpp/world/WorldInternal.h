#pragma once
// =============================================================================
// world/WorldInternal.h  -  PRIVATE to the world/*.cpp files. Not part of the engine API (that is world/World.h).
// =============================================================================
// The 3-D world used to be one 2,500-line file (world/*.cpp). It is now split by purpose:
//   WorldState.cpp         the shared world state (node table, cameras, bullets, hit events, recoil state)
//   WorldCollision.cpp     world-triangle cache + capsule-vs-world resolve + segment tests
//   SceneLoader.cpp        loadScene(): World_Scene.xml -> nodes
//   WorldAssets.cpp        init / skybox / GLTF & OBJ loading / static batching / resize
//   WorldUpdate.cpp        update() + fixedUpdate() + destroy(): the fixed-step simulation
//   NodeRegistry.cpp       create / find / spawn / clone / activate nodes, type-mismatch report
//   NodeHierarchy.cpp      parent/child: local -> world transform composition
//   WorldCamera.cpp        camera entities, view values, world -> screen
//   WorldInput.cpp         latched move / jump input
//   WorldQueries.cpp       collider components, raycasts, overlaps
//   CharacterMovement.cpp  capsule swept move, ground probe, head clearance, unstick

//   PhysicsQueries.cpp     Raycast / casts / overlaps + the bullet segment test
//   RigidBodies.cpp        AddForce / velocity / mass / gravity simulation
//   ContactEvents.cpp      OnCollision* / OnTrigger* detection
//   CharacterBody.cpp      MoveAndSlide / MoveAndCollide / Jump
//   WorldRender.cpp        render(): the per-frame draw
// =============================================================================
#include <chrono>
#include "world/World.h"
#include "render/RenderAPI.h"            // GPU types, mesh registry, all draw helpers
#include "animation/Animation3D.h"   // Anim3D::Animator, Skeleton
#include "core/UIRenderer.h"       // gFrameDt — real per-frame delta, for per-instance animation
#include "math/Vectors.h"
#include "world/Collider.h"
#include "foundation/EngineSettings.h"   // gSettings (was transitive via Collider.h)
#include "math/MatrixMath.h"
#include "core/DirtyFlag.h"
#include <android/asset_manager.h>
#include <GLES2/gl2.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <strings.h>   // strcasecmp — POSIX, available on Android/NDK
#include <stdint.h>
#include "render/LightSystem.h"
#include "foundation/EngineSettings.h"
#include "compat/GPUCompat.h"   // runtime-probed per-device capabilities
#include "io/FileSystem.h"
#include "render/GLStateDump.h"       // dump3DState() — was never included anywhere in the project
#include "foundation/RuntimeState.h"
#include <vector>

// Forward declarations for GLTF base-dir helpers defined in render/*.cpp.
// Declared here so world/*.cpp compiles independently of whether render/RenderAPI.h
// has been updated to include them.
void        API_setGLTFBaseDir (const char* dir);
const char* API_resolveGLTFUri (const char* uri, char* outBuf, int outBufSz);

#undef  TAG
#define TAG "3D"
#include "foundation/Log.h"

// =============================================================================
// Constants  (MAX_MESHES / STAGE_* / MAX_MESH_* are defined in render/RenderAPI.h)
// =============================================================================
// MAX_MAT / MAX_PART kept here for the old OBJ scene-parser path that still
// references them as local-struct limits inside loadScene().
#define MAX_MAT     32
#define MAX_PART    64
#define MAX_NODES   512   // was 128: Scene.Instantiate needs headroom (keep render/RenderAPI.h MAX_NODES_BATCHED in step)
#define MAX_CAMERAS 8
// STAGE_VERTS / STAGE_FACES come from render/RenderAPI.h via the transitive include chain.
// Re-define only if not already defined (render/RenderAPI.h is included before this point).
#ifndef STAGE_VERTS
#  define STAGE_VERTS 131072
#endif
#ifndef STAGE_FACES
#  define STAGE_FACES 262144
#endif
#ifndef MAX_MESHES
#  define MAX_MESHES 96
#endif


// ----------------------------------------------------------------------------
// Shared world state. Defined in WorldState.cpp. Kept in its own namespace so a global of the same name elsewhere
// in the engine can never collide with it at link time.
// ----------------------------------------------------------------------------
namespace WorldInternal {



// Recoil: drives BULLET SPREAD only (never moves the camera)

// Scene graph
extern Node3D*  gNodes[MAX_NODES];   extern int gNodeCount;     // heap nodes (each is the struct it was created as); a Node3D* never moves
extern std::vector<Node3D*> gRetiredNodes;                      // nodes dropped by a scene reset: kept alive so stale pointers cannot dangle
extern Node3D*  gPlayerNode;
extern Camera   gCameras[MAX_CAMERAS]; extern int gCameraCount;
extern Node3D*  gCameraNode;                                    // the scene's Camera3D node (scripts attach here - see getCameraNode)
extern Camera*  gActiveCam;
extern int      gW, gH;

// Latched player input (consumed by fixedUpdate)
extern float gMoveNX, gMoveNY, gMoveNZ;
extern bool  gMoveInputDirty;


// World collision (WorldCollision.cpp)
constexpr int MAX_WORLD_TRIS = 65536;  // all collision triangles of the level (was 8192: bigger models were silently cut off)
constexpr int MAX_COLNODES   = 2048;   // spatial chunks (a big model is split into ~3 m cells so a query only touches nearby triangles)
constexpr int MAX_NEAR_TRIS  = 12288;  // triangles gathered around ONE character per query
// Per-node AABB broad-phase table: the world-space AABB of a solid node's triangles plus its [triStart, triEnd) range
// in gCachedWorldTris. Tested first (6 compares) so a whole node is skipped when the capsule is far from it.
struct ColNodeAABB { float minX, minY, minZ, maxX, maxY, maxZ; int triStart, triEnd; const Node3D* node; };   // node: the MeshCollider3D the chunk belongs to
extern TDWorld::ColTri gCachedWorldTris[MAX_WORLD_TRIS];
extern ColNodeAABB     gColNodeAABBs[MAX_COLNODES];
extern int             gColNodeCount;
void InvalidateWorldTriCache();
extern int gTriChunk[MAX_WORLD_TRIS];                    // which gColNodeAABBs chunk (= which MeshCollider3D) each triangle belongs to
// THE collision broad phase: the indices (into gCachedWorldTris) of the triangles whose own bounding box overlaps the given box, found
// through a spatial grid, so a query touches only the triangles NEAR it, never every triangle of a big mesh. Returns how many (<= maxOut).
int worldTrisInBox(float minX, float minY, float minZ, float maxX, float maxY, float maxZ, int* out, int maxOut);
unsigned debugWorldTrisGeneration();                              // changes whenever debugWorldTris() would return different triangles
const TDWorld::ColTri* debugWorldTris(int& count);       // every triangle of every MeshCollider3D, in world space (what characters collide with)
bool resolveCollisions(Node3D* node, TDWorld::Vector3* outNormal);
// Push a character capsule (feet `pos`) out of every registered Box / Sphere / Capsule collider, each with ITS OWN shape.
// Returns true if anything was touched; *outNormal = the deepest contact's normal (floor-like when y > 0.65).
bool resolveRegisteredColliders(TDWorld::Vector3& pos, float radius, float height, TDWorld::Vector3* outNormal, const TDWorld::Collider* mover = nullptr);
bool segVsSphere (TDWorld::Vector3 A, TDWorld::Vector3 B, TDWorld::Vector3 C, float sr, float* hitT);
bool segVsCapsule(TDWorld::Vector3 rA, TDWorld::Vector3 rB, TDWorld::Vector3 cA, TDWorld::Vector3 cB, float cr, float* hitT);

}  // namespace WorldInternal

using namespace TDWorld;
using namespace WorldInternal;

static const float GRAVITY  = kDefaultGravity;
static const float TERMINAL_VELOCITY = 55.f;   // m/s: the fastest a falling body gets
#define gMgr gAPIMgr   // the asset manager (set by API_init); loadScene() opens the scene file with it

namespace TDWorld {
// A collider's shape in WORLD space, exactly what the physics tests: a collider on a bone (head / body) follows that bone,
// every other collider follows its node. Sphere: a = centre. Capsule: a, b = the two cap centres. Box: boxMin / boxMax (the AABB the physics uses).
struct ColliderWorld { TDWorld::ColliderShape shape = TDWorld::ColliderShape::Box; TDWorld::Vector3 a, b, boxMin, boxMax; float radius = 0.f; };
bool    colliderWorld(const Node3D* n, bool interpolated, float alpha, ColliderWorld& out);
// The nearest thing a moving node (a bullet) touches between a and b (world triangles and every other node's collider); false: nothing.
bool    projectileSweep(Node3D* self, const Vector3& a, const Vector3& b, float radius, Node3D*& hitNode, Vector3& point, Vector3& normal);
void    dispatchSweepHit(Node3D* mover, Node3D* other, const Vector3& point, const Vector3& normal, const Vector3& moverVel);   // OnCollisionEnter / OnTriggerEnter on both
void    moveByVelocity(float dt);                                                      // characters (slide + gravity) and plain nodes advance by their Velocity
bool    onBone(const Node3D* n);                                                      // on a bone, or below a bone-attached node
bool    nodeAttachMatrix(const Node3D* n, bool interpolated, float alpha, float* M16);   // bone-attached node -> full world matrix (column-major)
Vector3 renderWorldPos(Node3D* n, float alpha);   // where `n` is DRAWN at `alpha` (its parents' interpolated state composed in)
Vector3 renderWorldRot(Node3D* n, float alpha);
}
