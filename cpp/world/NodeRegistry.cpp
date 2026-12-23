// =============================================================================
// world/NodeRegistry.cpp  -  Creating, finding, spawning, cloning and (de)activating nodes; node type-mismatch report
// (split out of the old world/*.cpp; shared state: WorldInternal.h, public API: World.h)
// =============================================================================
#include "world/WorldInternal.h"
#include "world/NodeRig.h"
#include <atomic>
#include <thread>
#include <cstring>
#include <strings.h>

namespace TDWorld {

// =============================================================================
// Node API
// =============================================================================
// Registers a node that was just allocated as its struct (createNode<T> in world/World.h) and takes ownership of it.
Node3D* registerNode(Node3D* n, const char* name) {
    if (gNodeCount>=MAX_NODES) { LOGE("MAX_NODES"); delete n; return nullptr; }
    gNodes[gNodeCount++] = n;
    strncpy(n->name,name,63);
    n->transform.scale = TDWorld::Vector3::One();
    // A plain node has NO collider, NO mesh and is not a character: those are what Mesh3D / Collision3D / Character3D
    // add (their defaults are in nodes/Nodes.h). The 'Camera3D' anchor and script-host nodes ('Lobby' ...) are plain
    // Node3D, so they are neither drawn as an extra mesh nor collided with.
    return n;
}

// One counter for every node that is given an id (scene nodes, match characters, clones): ids are never reused in a run.
int allocNodeId() { static int sNext = 1; return sNext++; }

}  // namespace TDWorld

namespace TDWorld {
Node3D* findNodeBySid(const char* sid) {
    if (!sid || !sid[0]) return nullptr;
    for (int i=0;i<gNodeCount;i++) if (!strcmp(gNodes[i]->sid,sid)) return gNodes[i];
    return nullptr;
}
Node3D* findNode(const char* name) {
    for (int i=0;i<gNodeCount;i++) if (!strcmp(gNodes[i]->name,name)) return gNodes[i];
    return nullptr;
}
// id -> node in O(1). Parent links, bone-attached nodes, contact filtering and the render gates look nodes up by id many times per frame,
// so a linear scan over every node here made those loops quadratic. The table remembers where an id was found and is VERIFIED on every
// hit (nodes move around and ids get reused); a stale entry just falls back to the scan and refreshes itself.
Node3D* findNodeById(int id) {
    static int sSlot[4096];                                   // id -> index in gNodes + 1 (0 = unknown)
    const bool cacheable = id >= 0 && id < 4096;
    if (cacheable) {
        const int i = sSlot[id] - 1;
        if (i >= 0 && i < gNodeCount && gNodes[i]->id == id) return gNodes[i];
    }
    for (int i=0;i<gNodeCount;i++) if (gNodes[i]->id==id) { if (cacheable) sSlot[id] = i + 1; return gNodes[i]; }
    return nullptr;
}
Node3D* getPlayer() { return gPlayerNode; }

// =============================================================================
// Node lifecycle helpers: SetActive / Instantiate
// =============================================================================
void setNodeActive(Node3D* n, bool on) {
    if (!n || on == !n->inactive) return;
    Mesh3D* m = as<Mesh3D>(n);  Collision3D* c = as<Collision3D>(n);
    if (!on) {
        if (m) { m->wasVisible = m->visible;  m->visible = false; }
        if (c) { c->wasColliderEnabled = c->collider.enabled;  c->collider.enabled = false; }
        n->inactive = true;
        if (isMeshCollider(n)) InvalidateWorldTriCache();
    } else {
        n->inactive = false;
        if (m) m->visible = m->wasVisible;
        if (c) { c->collider.enabled = c->wasColliderEnabled;
                 c->body.InitState(n->transform.position, n->transform.rotation); }   // it may have been moved while inactive: no interpolation streak
        if (isMeshCollider(n)) InvalidateWorldTriCache();
    }
}
bool isNodeActive(const Node3D* n) { return n && !n->inactive; }

Node3D* cloneNode(Node3D* src, const TDWorld::Vector3& pos, const TDWorld::Vector3& rotDeg) {
    if (!src || src->is<Camera3D>()) return nullptr;
    // unique name: "Bullet" -> "Bullet(Clone)", "Bullet(Clone)2", ...
    char nm[64]; char base[48];
    strncpy(base, src->name, sizeof(base)-1); base[sizeof(base)-1] = 0;
    char* cut = strstr(base, "(Clone)"); if (cut) *cut = 0;     // cloning a clone keeps the name short
    snprintf(nm, sizeof(nm), "%s(Clone)", base);
    for (int k = 2; findNode(nm) && k < 10000; k++) snprintf(nm, sizeof(nm), "%s(Clone)%d", base, k);
    // the clone is the same struct as its source
    Node3D* n = nullptr;
    if      (src->is<Character3D>())  n = createNode<Character3D>(nm);
    else if (src->is<StaticBody3D>())  n = createNode<StaticBody3D>(nm);
    else if (src->is<Cube3D>())        n = createNode<Cube3D>(nm);
    else if (src->is<Capsule3D>())     n = createNode<Capsule3D>(nm);
    else if (src->is<Collision3D>())   n = createNode<Collision3D>(nm);
    else if (src->is<Mesh3D>())        n = createNode<Mesh3D>(nm);
    else if (src->is<Light3D>())       n = createNode<Light3D>(nm);
    else if (src->is<Line3D>())        n = createNode<Line3D>(nm);
    else                               n = createNode<Node3D>(nm);
    if (!n) return nullptr;
    n->id = allocNodeId();                          // clones used to share id 0: scripts.json Params and parent links are keyed by id

    n->SetTransform(src->transform);
    n->transform.position = pos;
    n->transform.rotation = rotDeg;
    n->noBatch     = true;                          // a clone is created after the static batch was baked and may move
    if (const Line3D* sl = as<Line3D>(src)) {                  // a clone keeps the line's points, widths, colours ... (not its Node3D part)
        Line3D* nl = as<Line3D>(n);
        nl->points = sl->points;  nl->startWidth = sl->startWidth;  nl->endWidth = sl->endWidth;  nl->loop = sl->loop;
        nl->worldSpace = sl->worldSpace;  nl->smooth = sl->smooth;  nl->smoothSegments = sl->smoothSegments;
        memcpy(nl->color, sl->color, sizeof nl->color);  memcpy(nl->endColor, sl->endColor, sizeof nl->endColor);  nl->gradient = sl->gradient;
        memcpy(nl->texture, sl->texture, sizeof nl->texture);  nl->textureMode = sl->textureMode;
        memcpy(nl->uvScale, sl->uvScale, sizeof nl->uvScale);  memcpy(nl->uvOffset, sl->uvOffset, sizeof nl->uvOffset);
        nl->alignment = sl->alignment;  nl->capMode = sl->capMode;  nl->joinMode = sl->joinMode;  nl->visible = sl->visible;
        nl->additive = sl->additive;  nl->depthTest = sl->depthTest;  nl->depthWrite = sl->depthWrite;  nl->renderQueue = sl->renderQueue;
        nl->castShadows = sl->castShadows;
    }
    if (const Mesh3D* sm = as<Mesh3D>(src)) {
        Mesh3D* m = as<Mesh3D>(n);
        m->visible = src->inactive ? sm->wasVisible : sm->visible;
        m->meshIdx = sm->meshIdx;                   // meshes are shared (cached by file); the animation state below is per node
    }
    if (const Collision3D* sc = as<Collision3D>(src)) {
        Collision3D* c = as<Collision3D>(n);
        c->collider = sc->collider;  c->hasCollider = sc->hasCollider;
        if (src->inactive) c->collider.enabled = sc->wasColliderEnabled;   // a clone of a switched-off node starts switched ON
        c->body = sc->body;
    }
    if (const Character3D* sh = as<Character3D>(src)) {
        Character3D* h = as<Character3D>(n);
        // the local player is unique: a clone of it is just a remote-controlled look-alike, never a second local player
        h->controller = (sh->controller == CONTROLLER_LOCAL) ? CONTROLLER_REMOTE : sh->controller;
        h->team = sh->team;  h->slot = -1;
        h->height = sh->height;  h->radius = sh->radius;  h->hp = sh->hp;  h->stepOffset = sh->stepOffset;
        LOGW("[Character] '%s' root capsule r=%.2f h=%.2f stepUp=%.2f", n->name, h->radius, h->height, h->stepOffset);
    }
    API_initNodeAnimation(n);                       // own pose/skin buffers when the mesh is skinned
    if (Collision3D* c = as<Collision3D>(n)) c->body.InitState(n->transform.position, n->transform.rotation);   // start interpolation AT the new transform
    return n;
}
}  // namespace TDWorld


// Declared at global scope in nodes/Nodes.h (must<T>() calls it unqualified), so it must be DEFINED at global scope
// too; inside namespace TDWorld it became TDWorld::nodeTypeMismatch and libmain.so failed to load with
// "cannot locate symbol _Z16nodeTypeMismatchPK6Node3DPKc".
void nodeTypeMismatch(const Node3D* n, const char* wanted) {
    // Report each (node, wanted type) pair once: a mistake that repeats every frame must not flood the log.
    static const Node3D* seenN[32]; static const char* seenW[32]; static int seen = 0;
    for (int i = 0; i < seen; i++) if (seenN[i] == n && seenW[i] == wanted) return;
    if (seen < 32) { seenN[seen] = n; seenW[seen] = wanted; seen++; }
    LOGE("node '%s' is a %s, not a %s", n ? n->name : "(null)", n ? n->type->name : "?", wanted);
}

namespace TDWorld {

// ── Deferred GL work requested by scripts ────────────────────────────────────
static std::vector<std::pair<int, std::string>> gPendingMeshLoads;       // (node id, path); touched only under SimLock
struct SpawnMeshReq { int id; std::string path; bool pivot; std::string rig; };
static std::vector<SpawnMeshReq> gPendingSpawnMeshes;                    // touched only under SimLock
static std::atomic<std::thread::id> gGlThread{std::thread::id()};
void markGLThread() { if (gGlThread.load() == std::thread::id()) gGlThread.store(std::this_thread::get_id()); }
bool onGLThread()   { return gGlThread.load() == std::this_thread::get_id(); }
void clearPendingMeshLoads() { gPendingMeshLoads.clear(); gPendingSpawnMeshes.clear(); }

void requestSpawnMesh(int nodeId, const char* path, bool pivotCenter, const char* rig) {
    if (path && *path) gPendingSpawnMeshes.push_back({nodeId, path, pivotCenter, rig ? rig : ""});
}
bool spawnMeshPending(int nodeId) {
    for (const auto& r : gPendingSpawnMeshes) if (r.id == nodeId) return true;
    return false;
}

void requestLoadMesh(Mesh3D* n, const char* path) {
    if (n && path && *path) gPendingMeshLoads.emplace_back(n->id, std::string(path));
}

void flushPendingGLWork() {
    if (!gPendingSpawnMeshes.empty()) {
        std::vector<SpawnMeshReq> todo;
        todo.swap(gPendingSpawnMeshes);
        for (const SpawnMeshReq& req : todo) {
            Node3D* n = findNodeById(req.id);
            if (!n) continue;                                          // destroyed meanwhile
            const char* dot = strrchr(req.path.c_str(), '.');
            const bool gltf = dot && (!strcasecmp(dot, ".gltf") || !strcasecmp(dot, ".glb"));
            bool ok;
            if (gltf) { gGltfPivotCenter = req.pivot; ok = loadGLTF(n, req.path.c_str()); gGltfPivotCenter = false; }
            else        ok = loadMesh(n, req.path.c_str());
            if (!ok) { LOGE("Instantiate: '%s' FAILED to load its mesh '%s' - it will not be drawn", n->name, req.path.c_str()); continue; }
            if (gltf && animatorOf(n)) applyRigToNode(n, req.rig.c_str());
        }
    }
    if (gPendingMeshLoads.empty()) return;
    std::vector<std::pair<int, std::string>> todo;
    todo.swap(gPendingMeshLoads);
    for (auto& req : todo) {
        Node3D* n = findNodeById(req.first);
        Mesh3D* m = n ? as<Mesh3D>(n) : nullptr;
        if (!m) continue;                                              // destroyed meanwhile
        if (!loadMesh(m, req.second.c_str())) LOGE("Mesh3D.LoadMesh('%s'): load failed", req.second.c_str());
    }
}

}  // namespace TDWorld

// NodeObject side of Node3D (declared in nodes/Nodes.h): the same rule scripts reach through Node3D.Active.
bool Node3D::IsActive() const         { return TDWorld::isNodeActive(this); }
void Node3D::SetActive(bool active)   { TDWorld::setNodeActive(this, active); }
