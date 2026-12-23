#pragma once
// =============================================================================
// world/World.h  —  3-D World Engine public API  (TDWorld namespace)
// =============================================================================
// Physics / rendering model (matches Unity):
//   update(dt)      — advance the fixed-step accumulator; calls fixedUpdate()
//                     the correct number of times; drives game logic.
//   fixedUpdate()   — ONE fixed physics step (FIXED_TIMESTEP = 0.02 s).
//                     All collision, gravity, movement live here.
//                     Writes PhysicsBody.currentState at the end of each step.
//   render()        — draws using lerp(previousState, currentState, alpha)
//                     so the rendered position is always smooth.
//
// This eliminates velocity-dependent jitter because:
//   • Penetration depth per step is bounded by speed × 0.02 s  (small)
//   • Render interpolation hides any residual discrete stepping artefacts
// =============================================================================

#include <android/asset_manager.h>
#include <cstdint>
#include "math/Vectors.h"
#include "world/Collider.h"
#include "nodes/NodeMatrix.h"      // nodeModelMatrix (moved from world/)
#include "nodes/Transform.h"

// Forward declaration only (no Animation3D.h include here) — see
// Node3D::animator below for why each node needs its own instance.
namespace Anim3D { struct Animator; }

// Forward declaration only (no ScriptComponent.h include here, which would
// pull in ScriptSystem.h -> this same file — see Node3D::GetScriptComponent
// below). Full definition + the out-of-line GetScriptComponent() body live
// in ScriptComponent.h.
namespace TDWorld { class ScriptComponent; }

// =============================================================================
// Engine limits
// =============================================================================

#include "nodes/Nodes.h"   // Node3D and the structs that extend it (Mesh3D, Collision3D, StaticBody3D, Character3D, Camera3D, Light3D)


// =============================================================================
// Camera  —  first-class entity (not a Node3D flag)
// =============================================================================
struct Camera {
    char  name[64];
    int   id;

    // Orbit
    float yaw;
    float pitch;            // clamped ±1.30 rad
    float fov;              // vertical FOV, radians (default 0.80)
    float roll = 0.f;       // tilt about the view axis, radians (Camera.gs: the recoil twitch of a shot); 0 = level

    // Physics-based eye
    float eyeRadius;        // eye collision sphere radius (default 0.15)

    // Resolved world-space eye position, written every frame by render() from the Camera3D node
    // (node world position = its parent's interpolated position + its local offset)
    float eyeX, eyeY, eyeZ;
    bool  onGround;
    float velY;

    // ── High-level access (same pattern as Node3D — see world/World.h above) ──────
    // eyeX/eyeY/eyeZ are the raw floats the renderer reads every frame;
    // these are just readable wrappers around them, not a second copy.
    TDWorld::Vector3 GetPosition() const {
        return TDWorld::Vector3(eyeX, eyeY, eyeZ);
    }
    void SetPosition(const TDWorld::Vector3& p) { eyeX = p.x; eyeY = p.y; eyeZ = p.z; }
    void SetPosition(float x, float y, float z) { eyeX = x; eyeY = y; eyeZ = z; }

    // Orbit angles, radians. yaw/pitch are what CameraScript actually drives
    // frame to frame — grouped here as one call instead of two separate
    // field writes so call sites read as "aim the camera", not two loose
    // floats that happen to be related.
    void SetYawPitch(float yawRad, float pitchRad) { yaw = yawRad; pitch = pitchRad; }

    // Facing derived from yaw only (orbit cameras have no roll and pitch
    // doesn't affect a ground-plane Forward/Right — matches Transform's
    // own Forward()/Right(), which make the same simplification).
    TDWorld::Vector3 Forward() const {
        return TDWorld::Vector3(sinf(yaw), 0.f, -cosf(yaw)).Normalised();
    }
    TDWorld::Vector3 Right() const {
        return TDWorld::Vector3(cosf(yaw), 0.f, sinf(yaw)).Normalised();
    }
};

// (There is no native Bullet any more: a bullet is a pooled Node3D driven by assets/scripts/Bullet.gs.)

// =============================================================================
// Externs
// =============================================================================

// =============================================================================
// TDWorld API
// =============================================================================
namespace TDWorld {

// ── Lifecycle ─────────────────────────────────────────────────────────────────
void    init       (AAssetManager* mgr);
void    resize     (int w, int h);

// update(dt) — call every render frame with real elapsed time.
//   Internally calls fixedUpdate() the correct number of times,
//   then updates alpha for render interpolation.
void    update     (float dt);

// fixedUpdate() — runs at FIXED_TIMESTEP (0.02 s, 50 Hz).
//   All physics, collision, gravity, and character movement run here.
//   You can call this manually for fine-grained control, but normally
//   update() drives it automatically.
void    fixedUpdate();

void    render     ();
void    destroy    ();
void    unloadScene();                       // drop every node / mesh / batch / skybox of the loaded scene(s) but keep the renderer: the next loadScene() starts clean (SceneManager, mode Single)

// ── Scene ─────────────────────────────────────────────────────────────────────
bool    loadScene  (const char* sceneFile);
// loadScene() reports how far it is: 0.10 the file is read, 0.30 it is parsed, 0.65 its assets / nodes are prepared (SceneManager maps them).
typedef void (*LoadPhaseFn)(float frac, const char* label);
void    setLoadPhase(LoadPhaseFn fn);

// ── Node API ──────────────────────────────────────────────────────────────────
Node3D* registerNode   (Node3D* n, const char* name);   // internal: takes ownership of a freshly allocated node (nullptr at MAX_NODES)
// Create a node AS the struct it needs to be:  createNode<Mesh3D>("Rock"), createNode<Character3D>("Guard") ...
// (plain createNode("x") = a basic Node3D). Returns nullptr at MAX_NODES.
template<class T = Node3D> inline T* createNode(const char* name) { return static_cast<T*>(registerNode(new T(), name)); }

// nodeModelMatrix(): nodes/NodeMatrix.h (included below)
int     allocNodeId();                       // a node id that is unique for this run
Node3D* findNodeBySid(const char* sid);      // by alpha:id ("player_character" for "@+id/player_character")

bool    loadMesh       (Node3D* n, const char* objFile);
// Gives a Cube3D (any Mesh3D) the built-in 1 x 1 x 1 m cube mesh in the solid colour r,g,b (0..1)
bool    loadCube       (Node3D* n, float r, float g, float b);
bool    loadQuad       (Node3D* n, float r, float g, float b, float width, float depth);   // the built-in flat rectangle (Quad3D)
bool    loadCapsule    (Node3D* n, float r, float g, float b);   // the built-in 2 m capsule (Capsule3D)
Node3D* findNode       (const char* name);
Node3D* findNodeById   (int id);

} // namespace TDWorld (reopened below — findNodeById must be visible first)

// Out-of-line: see the declarations + full explanation on Node3D above.
// nodeWorld(): world = parent.world o local. The parent's yaw (Y Euler degrees) turns the local offset when
// n->inheritRotation is set; scale is not composed (nodes are yaw-only). interpolated=true reads each node's render
// state (what is drawn at `alpha`) instead of its transform, so a child stays locked to its interpolated parent.
namespace TDWorld {
void nodeWorld(const Node3D* n, bool interpolated, float alpha, Vector3& pos, Vector3& rot);
void setNodeParent(Node3D* child, Node3D* parent);   // parent == nullptr detaches; refuses a cycle. Local values are kept as they are.
}
inline TDWorld::Vector3 Node3D::GetWorldPosition3D() const { TDWorld::Vector3 p, r; TDWorld::nodeWorld(this, false, 0.f, p, r); return p; }
inline TDWorld::Vector3 Node3D::GetWorldRotation3D() const { TDWorld::Vector3 p, r; TDWorld::nodeWorld(this, false, 0.f, p, r); return r; }
inline void Node3D::SetWorldPosition3D(const TDWorld::Vector3& w) {
    Node3D* par = parentId >= 0 ? TDWorld::findNodeById(parentId) : nullptr;
    if (!par) { transform.position = w; return; }
    TDWorld::Vector3 pp, pr; TDWorld::nodeWorld(par, false, 0.f, pp, pr);
    float yaw = inheritRotation ? pr.y * (3.14159265f / 180.f) : 0.f, c = cosf(yaw), s = sinf(yaw);
    TDWorld::Vector3 d = w - pp;
    transform.position = TDWorld::Vector3(d.x * c + d.z * s, d.y, -d.x * s + d.z * c);   // inverse of the yaw turn in nodeWorld
}
inline void Node3D::SetWorldRotation3D(const TDWorld::Vector3& w) {
    Node3D* par = parentId >= 0 ? TDWorld::findNodeById(parentId) : nullptr;
    if (!par || !inheritRotation) { transform.rotation = w; return; }
    TDWorld::Vector3 pp, pr; TDWorld::nodeWorld(par, false, 0.f, pp, pr);
    transform.rotation = w - pr;
}

namespace TDWorld {

Node3D* getPlayer      ();

// ── Camera entity API ─────────────────────────────────────────────────────────
Camera* createCamera    (const char* name);
Camera* getActiveCamera ();

void    setCameraFOV      (float fovRadians);     // default 0.80
int     getNodeCount      ();                     // total loaded node count
Node3D* getNodeAt         (int index);            // node by index (nullptr if OOB)
void    setCameraYaw      (float yawRadians);
void    setCameraRoll     (float rollRadians);
float   getCameraRoll     ();
void    setCameraPitch    (float pitchRadians);   // clamped ±1.30
void    rotateCameraBy    (float dYaw, float dPitch);
void    rotate            (float dYaw, float dPitch);   // legacy alias

float   getCameraYaw    ();
float   getCameraPitch  ();
float   getCameraFOV    ();
float   getAspectRatio  ();
// Scripts run on the simulation thread, which must not create GL objects. requestLoadMesh() queues the load; the GL thread
// performs it (flushPendingGLWork) at the start of the next frame it draws.
void    requestLoadMesh   (Mesh3D* n, const char* path);
void    markGLThread();           // called by the render thread every frame
bool    onGLThread();             // true only on the render thread: GL objects (VBOs, textures) may be created here and nowhere else
// A node a script Instantiate()d on the simulation thread: its mesh file (and rig) are loaded by the GL thread in flushPendingGLWork.
void    requestSpawnMesh  (int nodeId, const char* path, bool pivotCenter, const char* rig);
bool    spawnMeshPending  (int nodeId);
void    flushPendingGLWork();     // width / height of the view the renderer projects with
void    getCameraEye    (float& x, float& y, float& z);

// Expose the active Camera struct pointer for CameraScript direct access
Camera* getActiveCameraRaw();
Node3D* getCameraNode();   // the "Camera3D" anchor node of the active camera (nullptr before the scene has a camera)


// ── Player control ────────────────────────────────────────────────────────────
// These queue input to be consumed by the NEXT fixedUpdate() call.
// Calling them multiple times before the next fixed step is safe
// (latest value wins for move; jump is latched until consumed).
void    move   (float nx, float ny, float nz);    // legacy shim
void    moveEx (float nx, float nz, bool sprint); // sprint-aware
void    jump   ();

// Input bridge callbacks — set by app/AndroidEntry.cpp after PlayerScript is attached.
// TDWorld::move() and jump() forward to these.
// gLookDX/gLookDY
// are declared in engine/RuntimeState.h

extern void (*gMoveCallback)(float nx, float nz, bool sprint);
extern void (*gJumpCallback)();

// ── Collider component API ────────────────────────────────────────────────────
void    addBoxCollider     (Node3D* n, const Vector3& size);
void    addSphereCollider  (Node3D* n, float radius);
void    addCapsuleCollider (Node3D* n, float radius, float height);
void    removeCollider     (Node3D* n);

// ── Physics cast API  (Physics.* namespace in world/Collider.h also available) ─────
bool    Raycast      (const Vector3& origin, const Vector3& dir,
                      float maxDist, RaycastHit& hit);
bool    SphereCast   (const Vector3& origin, float radius,
                      const Vector3& dir, float maxDist, RaycastHit& hit);
bool    CapsuleCast  (const Vector3& p0, const Vector3& p1, float radius,
                      const Vector3& dir, float maxDist, RaycastHit& hit);
bool    BoxCast      (const Vector3& origin, const Vector3& halfExtents,
                      const Vector3& dir, float maxDist, RaycastHit& hit);
bool    LineCast     (const Vector3& start, const Vector3& end, RaycastHit& hit);
bool    CheckSphere  (const Vector3& center, float radius);
bool    CheckCapsule (const Vector3& p0, const Vector3& p1, float radius);
bool    CheckBox     (const Vector3& center, const Vector3& halfExtents);
int     OverlapSphere(const Vector3& center, float radius,
                      Collider** results, int maxResults);


// -- Node lifecycle helpers for scripts (Scene.Instantiate / node.SetActive) ------------------------------------
void    setNodeActive (Node3D* n, bool active);   // false: hidden + collider off + scripts paused; true: restores
bool    isNodeActive  (const Node3D* n);
// Copy of `src` (transform, mesh, collider, body, visible, stats) with its own animation state and the same
// scripts attached; the clone is placed at `pos`/`rotDeg`. nullptr when the node limit is reached or src can't be cloned.
Node3D* cloneNode     (Node3D* src, const TDWorld::Vector3& pos, const TDWorld::Vector3& rotDeg);

// Project a world-space point to pixel-space screen coordinates using the
// active camera's current yaw/pitch/eye/fov (same convention as the engine's
// own matPerspective/matLookAt). Returns false if the point is behind the
// camera or there is no active camera — callers should skip drawing in that
// case rather than plot a garbage/mirrored position.
bool    worldToScreen(float wx, float wy, float wz,
                      float screenW, float screenH,
                      float& outX, float& outY);



// ── Script-accessible physics helpers ────────────────────────────────────────
// Apply mesh depenetration to a sphere at (x,y,z) with radius r.
// Writes corrected position back and returns the contact normal.
// Used by CameraScript to push the camera eye out of geometry.
bool resolveSphereMesh(float& x, float& y, float& z, float radius,
                       Vector3* outNormal = nullptr, float capsuleHeight = 0.f);

// Unity CharacterController-style swept capsule move.
// pos: feet position (modified), vel: displacement this step.
// Returns floor normal (Zero if airborne). outGrounded set if landed.
TDWorld::Vector3 capsuleCastMove(TDWorld::Vector3& pos,
                                  const TDWorld::Vector3& vel,
                                  float radius, float height,
                                  bool isGravity, bool* outGrounded,
                                  const Collider* mover = nullptr);      // the moving character's collider: its layer / mask pick what blocks it

// groundProbe — how far below the character's feet is the nearest walkable support?
//   Considers (1) the TOP FACE of every registered Box/Capsule/Sphere collider (the engine
//   resolves those as AABBs — houses, trees, crates, Cube3D), (2) cached mesh triangles.
//   There is no world floor: with nothing below, the character keeps falling.
//   Returns the gap in metres: >0 = feet above the support, 0 = standing on it,
//   <0 = feet are that far BELOW the support top (a step up, at most stepUp).
//   Returns 1e9f when nothing is within [-stepUp, maxDist]. This is the single
//   "am I grounded?" query for script-side character physics: unlike
//   capsuleCastMove()'s flag it also sees box colliders and does not flicker.
float groundProbe(Node3D* node, float maxDist, float stepUp);
// Pushes the character out of everything it overlaps with the unified resolver (registered colliders + mesh); true if it touched anything.
bool charDepenetrate(Character3D* ch);
// Free space above the capsule's head (box undersides + mesh ceilings), capped at maxDist.
float headClearance(Node3D* node, float maxDist);
// True if a capsule with its feet at the given position overlaps solid geometry.
bool  capsuleOverlapsAt(Node3D* node, float fx, float fy, float fz);
// If the node is embedded in geometry, move it to the nearest free pose within maxDist.
bool  unstickNode(Node3D* node, float maxDist);

// ?? Physics queries (world/PhysicsQueries.cpp; script: Physics.Raycast, ...) ??????????????????????????????
struct PhysicsHit {
    bool      valid    = false;
    Vector3   point    = Vector3::Zero();
    Vector3   normal   = Vector3::Up();
    float     distance = 0.f;
    Node3D*   node     = nullptr;    // the node that was hit (null only if a collider has no owner)
};
// One ray: the nearest collider (or world triangle) it meets. `ignore` skips that node and everything below it (the shooter and its bone
// hit-boxes); includeTriggers lets the ray hit trigger colliders too (a character's head / body hit-boxes are triggers).
bool physRaycast    (const Vector3& origin, const Vector3& dir, float maxDist, PhysicsHit& hit, int layerMask = -1, Node3D* ignore = nullptr, bool includeTriggers = false);
int  physRaycastAll (const Vector3& origin, const Vector3& dir, float maxDist, PhysicsHit* out, int max, int layerMask = -1, Node3D* ignore = nullptr);   // nearest first
bool physSphereCast (const Vector3& origin, float radius, const Vector3& dir, float maxDist, PhysicsHit& hit, int layerMask = -1, Node3D* ignore = nullptr);
bool physBoxCast    (const Vector3& center, const Vector3& halfExtents, const Vector3& dir, float maxDist, PhysicsHit& hit, int layerMask = -1, Node3D* ignore = nullptr);
bool physCheckSphere(const Vector3& center, float radius, int layerMask = -1, Node3D* ignore = nullptr);
bool physCheckBox   (const Vector3& center, const Vector3& halfExtents, int layerMask = -1, Node3D* ignore = nullptr);
int  physOverlapSphere(const Vector3& center, float radius, Node3D** out, int max, int layerMask = -1, Node3D* ignore = nullptr);
int  physOverlapBox (const Vector3& center, const Vector3& halfExtents, Node3D** out, int max, int layerMask = -1, Node3D* ignore = nullptr);

// ?? Rigidbody-style bodies (world/RigidBodies.cpp; script: AddForce, SetVelocity, SetMass, ...) ????????????
enum class ForceMode : int { Force = 0, Acceleration = 1, Impulse = 2, VelocityChange = 3 };
void    rbAddForce   (Collision3D* c, const Vector3& v, ForceMode mode);
void    rbAddTorque  (Collision3D* c, const Vector3& v, ForceMode mode);
void    rbSetVelocity(Collision3D* c, const Vector3& v);
Vector3 rbGetVelocity(const Collision3D* c);
void    rbSetAngularVelocity(Collision3D* c, const Vector3& v);
void    rbClearForces(Collision3D* c);
void    simulateRigidBodies(float dt);        // fixedUpdate: integrate every simulated, non-kinematic body

// ?? Contact + trigger events (world/ContactEvents.cpp) ??????????????????????????????????????????????????????
enum class ContactEventKind : int { CollisionEnter, CollisionStay, CollisionExit, TriggerEnter, TriggerStay, TriggerExit };
// `receiver` is the node whose script is told; `info.other` is the node it touched. Set by the script layer.
using ContactCallback = void(*)(ContactEventKind kind, Node3D* receiver, const CollisionInfo& info);
void setContactCallback(ContactCallback cb);
void updateContactEvents(float dt);           // fixedUpdate: finds overlapping pairs, reports Enter / Stay / Exit

// ?? Character body (world/CharacterBody.cpp; script: MoveAndSlide, MoveAndCollide, Jump, IsOnFloor, ...) ??????
bool           charMoveAndSlide (Character3D* c, const Vector3& velocity);     // true if it touched something
CollisionInfo* charMoveAndCollide(Character3D* c, const Vector3& motion);      // the contact, or nullptr if the way was clear
void           charTeleport     (Character3D* c, const Vector3& position);     // respawn: moves it and clears velocity / floor state / interpolation
bool           charJump         (Character3D* c, float force);                 // only from the floor; true if it jumped
// seconds the script layer is currently running for (fixed step in OnMove / FixedUpdate, frame time in Update): MoveAndSlide scales by it
extern float gScriptDt;

// ── Physics time queries ──────────────────────────────────────────────────────
// Returns the current render interpolation alpha [0,1].
// Use to lerp positions for custom rendering outside the engine.
float         getInterpolationAlpha();


// ── Skybox ────────────────────────────────────────────────────────────────────
// Sphere skydome (equirectangular PNG, recommended):
//   #include "API.h"
//   API_setSkybox("sky_equirect.png");   // 2:1 panorama image
//
// Legacy 6-face stub (kept for source compat — does nothing useful):
void setSkybox(const char* right, const char* left,
               const char* top,   const char* bottom,
               const char* front, const char* back);

// ── GLTF/GLB mesh loader ──────────────────────────────────────────────────────
// Loads a .gltf or .glb file and assigns the mesh to node n.
// Works alongside loadMesh() (OBJ); both share the same gMeshes[] pool.
bool loadGLTF(Node3D* n, const char* gltfFile);

// ── Static batching ───────────────────────────────────────────────────────────
// Call once after all static scene nodes are loaded.
// Merges non-player, non-enemy geometry into per-texture VBOs: one draw call
// per unique texture instead of one per node.
// Call clearBatch() before destroy() or when reloading the scene.
void bakeBatch();
void clearBatch();

} // namespace TDWorld

