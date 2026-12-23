#pragma once
// =============================================================================
// nodes/Nodes.h  -  the native node types: plain structs that EXTEND Node3D.
// =============================================================================
//
//   NodeObject (foundation/)     root: type, activity, name.  Node3D and View (view/View.h) both extend it.
//   Node3D : NodeObject          basic node: identity, hierarchy, Transform, activity. Nothing else.
//     |- Mesh3D                  owns a 3D mesh (mesh handle, visibility, per-instance animation state)
//     |    `- Collision3D        a mesh that is also collidable (collider shape + physics body)
//     |         |- StaticBody3D  level geometry that never moves
//     |         `- Character3D   character data: team, controller, slot, health, capsule size
//     |- Camera3D                camera anchor node (the render camera itself is `struct Camera` in world/World.h)
//     |- Line3D                  a poly-line drawn as a ribbon (beams, trails, ropes); own shader, see world/LineBuild.cpp
//     `- Light3D                 light anchor node
//
// A node IS the struct it was created as: createNode<Character3D>(name). There is no kind enum and no facade:
// a Node3D* is turned into a derived type with  as<Mesh3D>(n)  (nullptr when the node is not one), and the
// same C++ hierarchy is what gets bound to GScript (Runtime/ : Class bind + base per struct).
// Everything a node DOES (AI, damage rules, movement, aim) lives in scripts, not here.
//
// Nodes are heap objects owned by the node pool (world/*.cpp); a Node3D* never moves.
// =============================================================================

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include "foundation/NodeObject.h"
#include "math/Vectors.h"
#include "nodes/ColliderData.h"
#include "nodes/Transform.h"

namespace Anim3D { struct Animator; }
namespace TDWorld { class ScriptComponent; }

namespace TDWorld {
constexpr int CONTROLLER_NONE   = -1;   // not a character
constexpr int CONTROLLER_LOCAL  =  0;   // this device's human
constexpr int CONTROLLER_AI     =  1;   // driven by a script
constexpr int CONTROLLER_REMOTE =  2;   // a human on another device
// (Who is a friend or a foe is a game rule: assets/scripts/Roles.gs. The engine stores only the team number.)
}

// ── Node3D: the basic node ────────────────────────────────────────────────────
struct Node3D : NodeObject {
    static inline const NodeType Type{"Node3D", &NodeObject::Type};
    // `type` (the struct this node really is) and is<T>() come from NodeObject.

    char name[64] = {0};
    char sid[48]  = {0};                   // scene id from the XML (alpha:id="@+id/player_character" -> "player_character"), "" = none
    int  id       = 0;
    int  parentId = -1;                    // parent node's id (-1 = root); resolved with TDWorld::findNodeById()
    TDWorld::Transform transform;          // LOCAL position / rotation (Euler degrees) / scale, relative to the parent node
                                           // (== world values when parentId is -1): the ONE copy
    // false = this node follows its parent's POSITION only; its rotation stays its own (a camera rig that looks where
    // the player aims, not where the player body faces). true = rotates with the parent (normal child behaviour).
    bool inheritRotation = true;

    // Follow a node by NAME and, optionally, one of its bones: attachNode = "Player", attachBone = "mixamorig:RightHand".
    // The node becomes a child of the named node as soon as that node exists (characters are spawned after the scene
    // loads), and its local position is then an offset from the bone. Yaw-only like every parent link.
    char attachNode[64] = {0};
    char attachBone[64] = {0};

    // A GScript can move this node every frame, so it must not be baked into the static batch.
    bool noBatch  = false;
    // SetActive(false) (TDWorld::setNodeActive): hidden, collider switched off, scripts paused.
    bool inactive = false;

    // m/s, world space. THE velocity of this node: a script assigns it directly (node.Velocity = ...), the engine integrates it every fixed step
    // (world/RigidBodies.cpp): a character is moved with sliding + gravity, a simulated rigid body by the physics, any other node by position += velocity * dt.
    TDWorld::Vector3 velocity = TDWorld::Vector3::Zero();

    Node3D() : NodeObject(&Type) {}
    ~Node3D() override = default;
    Node3D(const Node3D&) = delete;        // copy field-by-field per type (see cloneNode): a node has identity
    Node3D& operator=(const Node3D&) = delete;

    // NodeObject: identity + activity (SetActive is TDWorld::setNodeActive: hides, collider off, scripts paused).
    const char* GetName()  const override { return name; }
    void        SetName(const char* n) override { if (!n) n = ""; std::strncpy(name, n, sizeof(name) - 1); name[sizeof(name) - 1] = 0; }
    bool        IsActive() const override;
    void        SetActive(bool active) override;

    const TDWorld::Transform& GetTransform() const { return transform; }
    void SetTransform(const TDWorld::Transform& t) { transform.position = t.position; transform.rotation = t.rotation; transform.scale = t.scale; }

    TDWorld::Vector3 GetPosition() const           { return transform.position; }
    void SetPosition(const TDWorld::Vector3& p)    { transform.position = p; }
    void SetPosition(float x, float y, float z)    { transform.position = TDWorld::Vector3(x, y, z); }
    TDWorld::Vector3 GetRotation() const           { return transform.rotation; }
    void SetRotation(const TDWorld::Vector3& r)    { transform.rotation = r; }
    void SetRotation(float x, float y, float z)    { transform.rotation = TDWorld::Vector3(x, y, z); }
    TDWorld::Vector3 GetScale() const              { return transform.scale; }
    void SetScale(const TDWorld::Vector3& s)       { transform.scale = s; }
    void SetScale(float uniform)                   { transform.scale = TDWorld::Vector3(uniform, uniform, uniform); }

    void Translate(const TDWorld::Vector3& delta)  { transform.Translate(delta); }
    TDWorld::Vector3 Forward() const               { return transform.Forward(); }
    TDWorld::Vector3 Right()   const               { return transform.Right(); }
    void LookAt(const TDWorld::Vector3& target, bool includePitch = false) { transform.LookAt(target, includePitch); }

    // GetScriptComponent() (the GScripts attached to this node) comes from NodeObject.
    // World-space position / rotation, composed up the parentId chain (parent world + parent yaw applied to the local
    // offset). Set* converts a world value back to local. Defined in world/World.h.
    TDWorld::Vector3 GetWorldPosition3D() const;
    TDWorld::Vector3 GetWorldRotation3D() const;
    void SetWorldPosition3D(const TDWorld::Vector3& world);
    void SetWorldRotation3D(const TDWorld::Vector3& world);

protected:
    explicit Node3D(const NodeType* t) : NodeObject(t) {}
};

// ── Mesh3D: a node that owns a mesh. Without a Mesh3D a node has nothing to draw. ──
struct Mesh3D : Node3D {
    static inline const NodeType Type{"Mesh3D", &Node3D::Type};
    int  meshIdx    = -1;                  // handle into the mesh table (-1 = no mesh loaded)
    bool visible    = true;                // false = not drawn
    bool wasVisible = true;                // restored by SetActive(true)
    // Silhouette outline (Mesh3D.OutlineColor / OutlineWidth): a flat-coloured shell drawn behind the mesh. width 0 = none.
    float outlineRGB[3] = {1.f, 0.f, 0.f};
    float outlineWidth  = 0.f;             // line thickness as a percent of the screen height (0.3 = ~2 px at 720p), constant at any distance
    // Per-instance pose, created when the assigned mesh turns out to be skinned (API_initNodeAnimation).
    Anim3D::Animator* animator   = nullptr;   // heap-owned
    float*            skinnedOut = nullptr;   // heap-owned CPU skin output
    unsigned int      dynVBO     = 0;         // this node's own dynamic VBO (0 = none)

    Mesh3D() : Node3D(&Type) {}
protected:
    explicit Mesh3D(const NodeType* t) : Node3D(t) {}
};

// ── Collision3D: a collidable node (collider shape + physics body). ──
struct Collision3D : Mesh3D {
    static inline const NodeType Type{"Collision3D", &Mesh3D::Type};
    // Collision is owned by the collider and by nothing else (there is no separate "solid" flag):
    //   Box / Sphere / Capsule  registered in the CollisionWorld,
    //   Mesh                    the node's own triangles (MeshCollider3D in the scene file): world-triangle cache.
    TDWorld::Collider    collider;
    bool                 hasCollider = false;
    TDWorld::PhysicsBody body;
    bool                 wasColliderEnabled = true;   // restored by SetActive(true)
    bool                 projectile = false;          // moved by its Velocity with a collider: the engine sweeps it and raises OnCollisionEnter on a hit (a bullet)

    // -- Rigidbody-style state (script API: AddForce, AddTorque, SetVelocity, SetMass, SetKinematic, ...) --
    // The engine integrates a node (forces, gravity, damping, bounce / friction against the world) only while
    // `simulated` is true: the first AddForce / AddTorque / SetVelocity / SetAngularVelocity marks it. A kinematic node
    // is never pushed by forces (a script moves it). Characters are moved by MoveAndSlide instead (see Character3D).
    bool                 simulated = false;
    bool                 kinematic = false;
    bool                 useGravity = true;
    float                mass = 1.f, linearDamping = 0.f, angularDamping = 0.05f;
    TDWorld::Vector3     angVel = TDWorld::Vector3::Zero();      // m/s, rad/s
    TDWorld::Vector3     forceAcc = TDWorld::Vector3::Zero(), torqueAcc = TDWorld::Vector3::Zero();  // applied at the next step
    TDWorld::Vector3     lastWorldPos = TDWorld::Vector3::Zero();   // contact events: relative velocity
    bool                 lastWorldPosValid = false;

    Collision3D() : Mesh3D(&Type) {}
protected:
    explicit Collision3D(const NodeType* t) : Mesh3D(t) {}
};

// ── StaticBody3D: collidable level geometry that never moves. ──
struct StaticBody3D : Collision3D {
    static inline const NodeType Type{"StaticBody3D", &Collision3D::Type};
    StaticBody3D() : Collision3D(&Type) {}
};

// ── Cube3D: a 1 x 1 x 1 m cube centred on its position; the node's scale sizes it. ──
// A Node3D through Collision3D: it is drawn, collides when it has a collider, and can carry scripts.
struct Cube3D : Collision3D {
    static inline const NodeType Type{"Cube3D", &Collision3D::Type};
    Cube3D() : Collision3D(&Type) {}
};

// ── Capsule3D: a 2 m tall, 0.5 m radius capsule (axis Y) centred on its position; the node's scale sizes it. ──
struct Capsule3D : Collision3D {
    static inline const NodeType Type{"Capsule3D", &Collision3D::Type};
    Capsule3D() : Collision3D(&Type) {}
};

// ── Character3D: character DATA. Movement, damage rules and AI are scripts. ──
struct Character3D : Collision3D {
    static inline const NodeType Type{"Character3D", &Collision3D::Type};
    int   controller = TDWorld::CONTROLLER_NONE;   // CONTROLLER_*: who drives it
    int   team       = 0;                          // a number; what it means (friend / foe) is Roles.gs
    int   slot       = -1;                         // participant slot (Match.gs: the index of its ParticipantData) (-1 = not a match character)
    int   hp         = 0;
    float height     = 1.8f;                       // capsule height
    float radius     = 0.3f;                       // capsule radius
    float stepOffset = 0.5f;                      // highest step (door sill, stair riser) MoveAndSlide walks up (engine_config.toml player.stepUp)

    // -- CharacterBody results of the last MoveAndSlide / MoveAndCollide (world/CharacterBody.cpp) --
    bool             onFloor = false, onWall = false, onCeiling = false;
    TDWorld::Vector3 floorNormal = TDWorld::Vector3::Up();
    TDWorld::Vector3 lastMotion  = TDWorld::Vector3::Zero();   // displacement of the last move
    TDWorld::Vector3 realVelocity = TDWorld::Vector3::Zero();  // lastMotion / dt
    bool             manualMove = false;                       // a script called MoveAndSlide itself this step: the engine does not move it again
    float            pendingJump = 0.f;                        // Jump(force): applied to the next MoveAndSlide's y velocity
    static constexpr int MAX_SLIDES = 4;
    TDWorld::CollisionInfo slides[MAX_SLIDES];                 // what the last move touched
    int              slideCount = 0;

    Character3D() : Collision3D(&Type) {}

    bool IsLocalPlayer() const { return controller == TDWorld::CONTROLLER_LOCAL; }
    bool IsAI()          const { return controller == TDWorld::CONTROLLER_AI; }
    void Make(int ctrl, int teamId) { controller = ctrl; team = teamId; }
};

// ── Camera3D / Light3D: anchor nodes ──
struct Camera3D : Node3D {
    static inline const NodeType Type{"Camera3D", &Node3D::Type};
    Camera3D() : Node3D(&Type) {}
};
struct Light3D : Node3D {
    static inline const NodeType Type{"Light3D", &Node3D::Type};
    Light3D() : Node3D(&Type) {}
};

// ── Line3D: a poly-line drawn as a camera-facing (or transform-facing) ribbon: beams, trails, ropes, laser sights ──
// Declaration for scripts: assets/api/Line3D.gs. Drawn by world/LineBuild.cpp + render/LineRenderer.cpp (its own small unlit shader,
// after the opaque scene). Lines never cast shadows and are not part of any collision or picking.
struct Line3D : Node3D {
    static inline const NodeType Type{"Line3D", &Node3D::Type};
    enum Alignment   : int { AlignView = 0, AlignTransform = 1 };   // ribbon faces the camera | faces along the node's up (+Y) axis
    enum CapMode     : int { CapOpen = 0, CapRound = 1 };
    enum JoinMode    : int { JoinMiter = 0, JoinBevel = 1 };
    enum TextureMode : int { TexStretch = 0, TexTile = 1 };          // u runs 0..1 over the whole line | repeats every 1/UVScale.x metres

    // geometry
    std::vector<TDWorld::Vector3> points;       // control points (local to the node unless worldSpace)
    float startWidth = 0.05f, endWidth = 0.05f; // metres at the first / last point (linear in between, by length)
    bool  loop       = false;                   // connect the last point back to the first
    bool  worldSpace = false;                   // points are WORLD coordinates (the node's transform is ignored)
    bool  smooth     = false;                   // Catmull-Rom curve through the points
    int   smoothSegments = 6;                   // curve samples per control segment when smooth
    // appearance
    float color[4]    = {1.f, 1.f, 1.f, 1.f};   // RGBA 0..1 (at the start)
    float endColor[4] = {1.f, 1.f, 1.f, 1.f};   // RGBA at the end when gradient
    bool  gradient    = false;
    char  texture[128] = {0};                   // asset name of the line texture ("" = none: a flat colour)
    int   textureMode = TexStretch;
    float uvScale[2]  = {1.f, 1.f}, uvOffset[2] = {0.f, 0.f};
    unsigned int texId = 0;                     // resolved lazily by the renderer (0 = not loaded / none)
    bool  texResolved = false;
    // rendering
    int   alignment = AlignView;
    int   capMode   = CapOpen;
    int   joinMode  = JoinMiter;
    bool  visible   = true;
    bool  additive  = false;                    // additive blending (glows, beams) instead of alpha blending
    bool  depthTest = true, depthWrite = false;
    int   renderQueue = 0;                      // lower draws first; equal queues draw far to near
    bool  castShadows = false;                  // accepted for the scene files, but a ribbon never casts a shadow
    Line3D() : Node3D(&Type) {}
};

// Checked downcast: the node as a T, or nullptr when it is not one (or n is null).
template<class T> inline T*       as(Node3D* n)       { return n && n->is<T>() ? static_cast<T*>(n) : nullptr; }
template<class T> inline const T* as(const Node3D* n) { return n && n->is<T>() ? static_cast<const T*>(n) : nullptr; }

// Null-safe questions for code that scans every node (a non-character is simply "no").
inline bool isCharacter  (const Node3D* n) { const Character3D* c = as<Character3D>(n); return c && c->controller != TDWorld::CONTROLLER_NONE; }
inline bool isLocalPlayer(const Node3D* n) { const Character3D* c = as<Character3D>(n); return c && c->IsLocalPlayer(); }
inline bool isAI         (const Node3D* n) { const Character3D* c = as<Character3D>(n); return c && c->IsAI(); }
// A node whose collider is the node's own triangles (MeshCollider3D). Mesh colliders live in the world-triangle cache,
// never in the CollisionWorld, and every box-based test must skip them.
inline bool isMeshCollider(const Node3D* n) { const Collision3D* c = as<Collision3D>(n); return c && c->hasCollider && c->collider.shape == TDWorld::ColliderShape::Mesh; }
inline bool isVisible    (const Node3D* n) { const Mesh3D* m = as<Mesh3D>(n);          return m && m->visible; }
inline int  meshIndexOf  (const Node3D* n) { const Mesh3D* m = as<Mesh3D>(n);          return m ? m->meshIdx : -1; }
inline bool hasCollider  (const Node3D* n) { const Collision3D* c = as<Collision3D>(n); return c && c->hasCollider; }
inline int   charHealth  (const Node3D* n) { const Character3D* c = as<Character3D>(n); return c ? c->hp : 0; }
inline int   charTeam    (const Node3D* n) { const Character3D* c = as<Character3D>(n); return c ? c->team : 0; }
inline int   charSlot    (const Node3D* n) { const Character3D* c = as<Character3D>(n); return c ? c->slot : -1; }
inline float charHeight  (const Node3D* n) { const Character3D* c = as<Character3D>(n); return c ? c->height : 0.f; }
inline float charRadius  (const Node3D* n) { const Character3D* c = as<Character3D>(n); return c ? c->radius : 0.f; }
inline Anim3D::Animator* animatorOf(const Node3D* n) { const Mesh3D* m = as<Mesh3D>(n); return m ? m->animator : nullptr; }
inline unsigned int      dynVBOOf  (const Node3D* n) { const Mesh3D* m = as<Mesh3D>(n); return m ? m->dynVBO : 0u; }

// The node as a T, when the calling code KNOWS it must be one (it created it as one, or already checked).
// A mismatch is a bug: it is logged (nodeTypeMismatch) and a scratch T is returned so the game does not crash.
void nodeTypeMismatch(const Node3D* n, const char* wanted);
template<class T> inline T& must(Node3D* n) {
    if (T* t = as<T>(n)) return *t;
    nodeTypeMismatch(n, T::Type.name);
    static T scratch; return scratch;
}
