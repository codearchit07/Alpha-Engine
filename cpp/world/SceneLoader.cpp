// =============================================================================
// world/SceneLoader.cpp  -  loadScene(): reads World_Scene.xml (the <AlphaScene> format) and creates the nodes
// (shared state: WorldInternal.h, public API: World.h)
// =============================================================================
//
// FORMAT (see assets/World_Scene.xml for a complete example)
//
//   <AlphaScene xmlns:alpha="https://alpha-engine.dev/xml" alpha:name="World">
//     <Environment alpha:id="@+id/environment" alpha:skybox="assets://Images/skyBox.jpeg"/>
//     <Light3D     alpha:id="@+id/scene_lights" alpha:source="assets://world.lgt"/>
//     <Character3D alpha:id="@+id/player_character" alpha:name="PlayerCharacter"> ... </Character3D>
//     <StaticBody3D alpha:id="@+id/peak" alpha:name="Peak"> <Transform/> <Mesh3D/> <MeshCollider3D/> </StaticBody3D>
//   </AlphaScene>
//
//   Node elements    Node3D Mesh3D Collision3D StaticBody3D Cube3D Capsule3D Character3D Camera3D Light3D
//   Node attributes  alpha:id (@+id/<key>)  alpha:name  alpha:visible  alpha:noBatch  alpha:inheritRotation
//                    alpha:color="r,g,b"  alpha:attachTo  alpha:attachBone  alpha:parent
//                    Character3D also: alpha:hp alpha:team alpha:controller ("local" | "ai": a PLACED character)
//   Child elements   <Transform alpha:position="x,y,z" alpha:rotation="x,y,z" alpha:scale="x,y,z"/>   (LOCAL to the parent)
//                    <Mesh3D alpha:src="assets://..." alpha:rig="humanoid"/>      (a mesh COMPONENT: has src, no id / name)
//                    <BoxCollider3D alpha:size alpha:center alpha:trigger/>  <SphereCollider3D alpha:radius .../>
//                    <CapsuleCollider3D alpha:radius alpha:height alpha:center .../>
//                    <MeshCollider3D/>                  (the node's own triangles)
//                    any node element                   (a nested node: a CHILD, its transform is local to the parent)
//   There is no "solid" attribute: a node collides only if it has a collider child.
//   The attribute prefix is irrelevant to the parser: alpha:name and name both work.
//   A Character3D is a REAL node (no template flag). game.data's participants adopt / clone it (world/NodeRegistry.cpp).
// =============================================================================
#include <map>
#include "world/Layers.h"
#include "world/WorldInternal.h"
#include "loaders/MiniXml.h"
#include "world/SceneDesc.h"
#include "world/SceneParseV2.h"
#include "world/LineBuild.h"
#include "world/SceneHooks.h"
#include "world/NodeRig.h"
#include "loaders/XmlAttrs.h"

namespace TDWorld {

// ── attribute helpers: the namespace prefix is ignored ("alpha:name" == "name") ──
static const std::string* attrPtr(const MiniXml::Element& e, const char* key) {
    for (const auto& a : e.attrs) {
        const char* n = a.first.c_str();
        const char* c = strrchr(n, ':'); if (c) n = c + 1;
        if (!strcmp(n, key)) return &a.second;
    }
    return nullptr;
}
static bool        hasAttr(const MiniXml::Element& e, const char* k) { return attrPtr(e, k) != nullptr; }
static std::string strAttr(const MiniXml::Element& e, const char* k, const char* d = "") { const std::string* v = attrPtr(e, k); return v ? *v : std::string(d); }
static float       numAttr(const MiniXml::Element& e, const char* k, float d) { const std::string* v = attrPtr(e, k); return v ? (float)atof(v->c_str()) : d; }
static int         intAttr(const MiniXml::Element& e, const char* k, int d)   { const std::string* v = attrPtr(e, k); return v ? atoi(v->c_str()) : d; }
static bool        boolAttr(const MiniXml::Element& e, const char* k, bool d) {
    const std::string* v = attrPtr(e, k); if (!v) return d;
    return *v == "true" || *v == "1" || *v == "yes" || *v == "True";
}

// "assets://Images/sky.jpeg" -> "Images/sky.jpeg": the loaders take paths relative to the assets root.
static void copyPath(char* dst, size_t cap, const std::string& src) {
    const char* s = src.c_str();
    if (!strncmp(s, "assets://", 9)) s += 9; else if (!strncmp(s, "res://", 6)) s += 6;
    strncpy(dst, s, cap - 1); dst[cap - 1] = 0;
}
static void copyStr(char* dst, size_t cap, const std::string& src) { strncpy(dst, src.c_str(), cap - 1); dst[cap - 1] = 0; }

// "x,y,z" (or "x y z"). A single number fills all three. Returns how many numbers were read.
static int parseVec(const std::string& v, float* out, int maxN) {
    char tmp[256]; strncpy(tmp, v.c_str(), 255); tmp[255] = 0;
    for (char* c = tmp; *c; c++) if (*c == ',') *c = ' ';
    int n = 0; char* save = nullptr;
    for (char* t = strtok_r(tmp, " \t", &save); t && n < maxN; t = strtok_r(nullptr, " \t", &save)) out[n++] = (float)atof(t);
    if (n == 1) for (int i = 1; i < maxN; i++) out[i] = out[0];
    return n;
}
// "@+id/player_character" -> "player_character"
static void copyId(char* dst, size_t cap, const std::string& raw) {
    const char* s = raw.c_str();
    const char* slash = strrchr(s, '/');
    if (slash && s[0] == '@') s = slash + 1;
    strncpy(dst, s, cap - 1); dst[cap - 1] = 0;
}

static bool ieq(const std::string& a, const char* b) { return !strcasecmp(a.c_str(), b); }

static bool nodeTypeOf(const std::string& tag, SceneType& out) {
    static const struct { const char* n; SceneType k; } T[] = {
        {"Node3D",SceneType::Generic},{"NodeObject",SceneType::Generic},{"Mesh3D",SceneType::Mesh},{"Quad3D",SceneType::Quad},{"Collision3D",SceneType::Collision},
        {"StaticBody3D",SceneType::StaticBody},{"Cube3D",SceneType::Cube},{"Capsule3D",SceneType::Capsule},
        {"Character3D",SceneType::Character},{"Camera3D",SceneType::Camera},{"Light3D",SceneType::Light},{"Line3D",SceneType::Line},
    };
    for (const auto& e : T) if (ieq(tag, e.n)) { out = e.k; return true; }
    return false;
}
// <Mesh3D alpha:src=".."/> inside a node is that node's MESH (a component). A <Mesh3D> that has an id / a name or
// children of its own is a nested NODE instead.
static bool isMeshComponent(const MiniXml::Element& c) {
    return ieq(c.name, "Mesh3D") && hasAttr(c, "src") && !hasAttr(c, "id") && !hasAttr(c, "name") && c.children.empty();
}
static bool colliderTypeOf(const std::string& tag, ParsedCollision::Type& out) {
    if (ieq(tag, "BoxCollider3D"))     { out = ParsedCollision::Box;     return true; }
    if (ieq(tag, "SphereCollider3D"))  { out = ParsedCollision::Sphere;  return true; }
    if (ieq(tag, "CapsuleCollider3D")) { out = ParsedCollision::Capsule; return true; }
    if (ieq(tag, "MeshCollider3D"))    { out = ParsedCollision::Mesh;    return true; }
    return false;
}

static void fillNodeDesc(const MiniXml::Element& e, SceneNodeDesc& nd, SceneType kind, int index) {
    nd.kind = kind; nd.line = e.line;
    if (hasAttr(e, "id")) copyId(nd.sid, sizeof(nd.sid), strAttr(e, "id"));
    if (hasAttr(e, "name")) { copyStr(nd.name, sizeof(nd.name), strAttr(e, "name")); nd.nameSet = true; }
    else if (nd.sid[0])     { copyStr(nd.name, sizeof(nd.name), nd.sid);             nd.nameSet = true; }
    else snprintf(nd.name, sizeof(nd.name), "Node_%d", index);

    nd.hp      = intAttr(e, "hp", -1);
    nd.team    = intAttr(e, "team", -1);
    nd.render  = boolAttr(e, "visible", true);
    nd.noBatch = boolAttr(e, "noBatch", false);
    nd.inheritRotation = boolAttr(e, "inheritRotation", true);
    if (hasAttr(e, "color"))      parseVec(strAttr(e, "color"), nd.color, 3);
    if (kind == SceneType::Line) for (const auto& a : e.attrs) {      // <Line3D ...>: its attributes, parsed by applyLineAttrs()
        const char* k = a.first.c_str(); if (const char* col = strrchr(k, ':')) k = col + 1;
        nd.lineAttrs.emplace_back(k, a.second);
    }
    if (hasAttr(e, "attachTo"))   copyStr(nd.attachNode, sizeof(nd.attachNode), strAttr(e, "attachTo"));    // follow this node (by name) ...
    if (hasAttr(e, "attachBone")) copyStr(nd.attachBone, sizeof(nd.attachBone), strAttr(e, "attachBone"));  // ... at this bone
    if (hasAttr(e, "parent"))     copyStr(nd.parentName, sizeof(nd.parentName), strAttr(e, "parent"));      // flat parent by name (optional)
    if (hasAttr(e, "source"))     copyPath(nd.lgt, sizeof(nd.lgt), strAttr(e, "source"));                   // Light3D: the .lgt file

    // controller: "local" = the human on this device, "ai" = a bot (a PLACED character; match characters come from game.data)
    const std::string ctl = strAttr(e, "controller");
    if (ctl == "local") nd.player = true; else if (ctl == "ai") nd.enemy = true;

    for (const auto& c : e.children) {
        ParsedCollision::Type ct;
        SceneType childKind;
        if (ieq(c.name, "Transform")) {
            if (hasAttr(c, "position")) parseVec(strAttr(c, "position"), nd.pos, 3);
            if (hasAttr(c, "rotation")) parseVec(strAttr(c, "rotation"), nd.rot, 3);
            if (hasAttr(c, "scale"))    parseVec(strAttr(c, "scale"),    nd.scale, 3);
        }
        else if (isMeshComponent(c)) {
            if (nd.mesh[0]) LOGW("Scene line %d: '%s' has more than one <Mesh3D>; the last one wins", c.line, nd.name);
            copyPath(nd.mesh, sizeof(nd.mesh), strAttr(c, "src"));
            if (hasAttr(c, "rig")) copyStr(nd.rig, sizeof(nd.rig), strAttr(c, "rig"));
            if (hasAttr(c, "visible")) { nd.render = boolAttr(c, "visible", true); nd.meshVisibleSet = true; }
        }
        else if (colliderTypeOf(c.name, ct)) {
            if (nd.col.type != ParsedCollision::None) LOGW("Scene line %d: '%s' has more than one collider; the last one wins", c.line, nd.name);
            nd.col.type = ct;
            if (hasAttr(c, "size"))   parseVec(strAttr(c, "size"), nd.col.size, 3);
            if (hasAttr(c, "radius")) nd.col.radius = numAttr(c, "radius", nd.col.radius);
            if (hasAttr(c, "height")) nd.col.height = numAttr(c, "height", nd.col.height);
            if (hasAttr(c, "center")) parseVec(strAttr(c, "center"), nd.col.center, 3);
            nd.col.trigger = boolAttr(c, "trigger", false);
            if (hasAttr(c, "layer") && !parseLayer(strAttr(c, "layer"), nd.col.layer)) LOGW("Scene line %d: alpha:layer is not a layer", c.line);
            if (hasAttr(c, "mask")) { if (parseLayerMask(strAttr(c, "mask"), nd.col.mask)) nd.col.maskSet = true; else LOGW("Scene line %d: alpha:mask is not a layer list", c.line); }
        }
        else if (nodeTypeOf(c.name, childKind)) { /* a nested node: collected by collectNodes */ }
        else LOGW("Scene line %d: unknown element <%s> inside '%s'", c.line, c.name.c_str(), nd.name);
    }
}

// A node element and its nested node elements -> D (depth-first; a nested node's `parent` is its enclosing node)
static void collectNodes(const MiniXml::Element& e, SceneType kind, int parent, std::vector<SceneNodeDesc>& D) {
    D.emplace_back();
    const int me = (int)D.size() - 1;
    D[me].parent = parent;
    fillNodeDesc(e, D[me], kind, me);
    for (const auto& c : e.children) {
        SceneType ck;
        if (isMeshComponent(c)) continue;
        if (nodeTypeOf(c.name, ck)) collectNodes(c, ck, me, D);
    }
}

// What a node's mesh is supposed to be, for the post-load verification below.
static const char* expectedMeshKind(SceneType k) {
    switch (k) { case SceneType::Cube: return "built-in cube"; case SceneType::Capsule: return "built-in capsule"; case SceneType::Quad: return "built-in quad"; default: return "file"; }
}

// Pending work for the layers above world/ (see world/SceneHooks.h)
static std::vector<SceneScriptRef> gPendingScripts;
static std::vector<SceneUiRef>     gPendingUi;

// A node's <Script> elements: the plain ones are queued for this node, the role ones become scene-wide rules (see SceneDesc.h).
static void queueNodeScripts(int nodeId, const SceneNodeDesc& s) {
    for (const SceneScript& sc : s.scripts) {
        if (!sc.role.empty()) { LOGW("Scene: <Script alpha:role=\"%s\"> ignored (roles are gone: put the script in the prefab of that character)", sc.role.c_str()); continue; }
        gPendingScripts.push_back({nodeId, sc.path, sc.params});
    }
}
void drainSceneScripts(std::vector<SceneScriptRef>& out) { out.swap(gPendingScripts); gPendingScripts.clear(); }
void drainSceneUi(std::vector<SceneUiRef>& out)          { out.swap(gPendingUi);      gPendingUi.clear(); }
void clearSceneLoaderState() { gPendingScripts.clear(); gPendingUi.clear(); }
bool hasPendingSceneScripts()                            { return !gPendingScripts.empty(); }

static bool readAssetText(const std::string& path, std::string& out) {
    AAsset* a = FileSystem::openAsset(path.c_str());
    if (!a) return false;
    const int sz = (int)AAsset_getLength(a);
    out.resize(sz > 0 ? sz : 0);
    if (sz > 0) AAsset_read(a, &out[0], sz);
    AAsset_close(a);
    return true;
}

struct SpawnResult { int nodes = 0, problems = 0; std::vector<Node3D*> spawned; };

// PASS 2 of loading: parents by name, spawn order, node creation, verification. `rootParentId` >= 0 hangs the description roots under that
// node (prefab instancing); `runtime` = created after the static batch was baked (never batched, no character templates).
static SpawnResult spawnDescs(std::vector<SceneNodeDesc>& D, int rootParentId, bool runtime, const char* label)
{
    // parents given by NAME (alpha:parent="...") resolve to an index when not already nested
    const int N = (int)D.size();
    for (int i=0;i<N;i++) {
        if (D[i].parent!=-1 || !D[i].parentName[0]) continue;
        for (int j=0;j<N;j++) if (j!=i && !strcmp(D[j].name, D[i].parentName)) { D[i].parent=j; break; }
    }
    for (int i=0;i<N;i++)
        if (D[i].parent!=-1 && !D[i].parentName[0]) { strncpy(D[i].parentName, D[D[i].parent].name, 63); D[i].parentName[63]=0; }

    // Spawn order: depth-first, parents strictly before children, siblings in file order.
    std::vector<std::vector<int>> kids(N);
    for (int i=0;i<N;i++) if (D[i].parent!=-1) kids[D[i].parent].push_back(i);
    std::vector<int> order; order.reserve(N);
    std::vector<bool> seen(N,false);
    {
        std::vector<int> st;
        for (int r=N-1;r>=0;r--) if (D[r].parent==-1) st.push_back(r);
        while (!st.empty()) {
            int i=st.back(); st.pop_back();
            if (seen[i]) continue;
            seen[i]=true; order.push_back(i);
            for (int c=(int)kids[i].size()-1;c>=0;c--) st.push_back(kids[i][c]);
        }
        for (int i=0;i<N;i++) if (!seen[i]) {   // only reachable through a parent: cycle
            LOGW("Scene: node '%s' is part of a parent cycle — spawned as a root", D[i].name);
            D[i].parent=-1; seen[i]=true; order.push_back(i);
        }
    }

    // =========================================================================
    // PASS 2 — spawn
    // =========================================================================
    std::vector<int> spawnedId(N,-1);   // Node3D::id of each desc's Node3D, or -1 if it made none
    std::vector<Node3D*> spawned(N,nullptr);
    int nodeCount=0, problems=0;

    for (int oi=0; oi<(int)order.size(); oi++) {
        const int i = order[oi];
        SceneNodeDesc& s = D[i];
        SceneType k = s.kind;

        // ── Camera (separate Camera struct) ──────────────────────────────────
        if (k==SceneType::Camera) {
            // The camera's tunables are the <Camera3D>'s own alpha: attributes (engine_config.toml no longer has a "camera" block).
            // What the element does not write keeps the engine default. gSettings.camera is where the engine and Camera3D.EyeHeight / Distance read them.
            if (s.camFov         != kUnset) gSettings.camera.fovDefault  = s.camFov;
            if (s.camDistance    != kUnset) gSettings.camera.distance    = s.camDistance;
            if (s.camRightOffset != kUnset) gSettings.camera.rightOffset = s.camRightOffset;
            if (s.camEyeHeight   != kUnset) gSettings.camera.eyeHeight   = s.camEyeHeight;
            if (s.camMaxPitch    != kUnset) gSettings.camera.maxPitch    = s.camMaxPitch;
            if (s.camMinPitch    != kUnset) gSettings.camera.minPitch    = s.camMinPitch;
            Camera* cam=createCamera(s.name); if (!cam) continue;
            cam->id=allocNodeId();
            cam->yaw=0.f; cam->pitch=0.40f;
            cam->fov         = gSettings.loaded ? gSettings.camera.fovDefault : 0.80f;
            if (!gActiveCam) {
                gActiveCam=cam;
                // The first camera also gets a Camera3D node so a scene <Script> can attach to it
                // ("Camera3D": { "Scripts": ["Camera.gs"] }) and GetComponent<Camera3D>() finds it.
                if (Camera3D* an = createNode<Camera3D>("Camera3D")) {
                    an->id = allocNodeId(); copyStr(an->sid, sizeof(an->sid), std::string(s.sid));
                    gCameraNode = an; an->inheritRotation = s.inheritRotation;
                    an->transform.position = Vector3(s.pos[0], s.pos[1], s.pos[2]);
                    queueNodeScripts(an->id, s);
                }
            }
            continue;
        }

        // ── Payload-only elements: skybox / light file (no node) ─────────────
        if (s.isEnv) {                                   // <Environment>: laid over world.lgt + engine_config.toml; kept across a later Light3D load (EngineSettings_apply)
            EngineSettings_applyEnvironment(s.env);
            continue;
        }
        if (s.isSky) {
            if (s.sky[0]) { API_setSkybox(s.sky); LOGI("  [Sky] setSkybox('%s')", s.sky); }
            else LOGW("Scene: <SkyBox> '%s' has no usable texture", s.name);
            continue;
        }
        if (k==SceneType::Light) {
            if (s.lgt[0]) {
                LightSystem_load(s.lgt, gMgr);
                // LightSystem_load() resets gLightData to defaults + world.lgt values;
                // re-apply the engine_config.toml "graphics" keys that must override them.
                EngineSettings_apply();
                LOGI("  [Light] loaded '%s'", s.lgt);
            } else LOGW("Scene: Light3D '%s' has no alpha:source - skipped", s.name);
            continue;
        }

        // ── Create the node as the STRUCT it needs to be ─────────────────────
        // The element name is a floor, never a ceiling: a node that has a mesh is at least a Mesh3D, one with a
        // collider at least a Collision3D, one with controller= a Character3D.
        enum { R_NODE, R_MESH, R_COLLISION, R_STATIC, R_CUBE, R_CAPSULE, R_CHARACTER, R_LINE };
        int need = R_NODE;
        switch (k) { case SceneType::Mesh: need=R_MESH; break; case SceneType::Collision: need=R_COLLISION; break;
                     case SceneType::StaticBody: need=R_STATIC; break; case SceneType::Character: need=R_CHARACTER; break;
                     case SceneType::Cube: need=R_CUBE; break; case SceneType::Capsule: need=R_CAPSULE; break; case SceneType::Quad: need=R_MESH; break; case SceneType::Line: need=R_LINE; break; default: break; }
        if (s.mesh[0] && need < R_MESH && need != R_LINE) need = R_MESH;
        if (s.col.type!=ParsedCollision::None && (need == R_NODE || need == R_MESH)) need = R_COLLISION;
        if (s.player || s.enemy) need = R_CHARACTER;
        if (k == SceneType::Line) need = R_LINE;
        Node3D* n = nullptr;
        switch (need) {
            case R_CHARACTER: n = createNode<Character3D>(s.name); break;
            case R_STATIC:    n = createNode<StaticBody3D>(s.name); break;
            case R_CUBE:      n = createNode<Cube3D>(s.name);       break;
            case R_CAPSULE:   n = createNode<Capsule3D>(s.name);    break;
            case R_COLLISION: n = createNode<Collision3D>(s.name);  break;
            case R_MESH:      n = createNode<Mesh3D>(s.name);       break;
            case R_LINE:      n = createNode<Line3D>(s.name);       break;
            default:          n = createNode<Node3D>(s.name);       break;
        }
        if (!n) continue;
        spawned[i] = n;
        if (Line3D* ln = as<Line3D>(n)) applyLineAttrs(*ln, s.lineAttrs);
        Mesh3D*      mn = as<Mesh3D>(n);
        Collision3D* cn = as<Collision3D>(n);
        Character3D* hn = as<Character3D>(n);

        // Every node gets its own unique id (children reference their parent by id; script Params (<Param>) are keyed by it).
        n->id = allocNodeId();
        copyStr(n->sid, sizeof(n->sid), std::string(s.sid));
        spawnedId[i] = n->id;

        // parentId: only a parent that itself became a Node3D can be referenced.
        n->parentId = (s.parent==-1) ? rootParentId : -1;     // a prefab's root hangs under rootParentId
        if (s.parent!=-1) {
            if (spawnedId[s.parent]!=-1) n->parentId = spawnedId[s.parent];
            else LOGW("Scene: '%s' is nested under '%s', which is not a Node3D — parentId stays -1", s.name, D[s.parent].name);
        }

        // A character placed with controller= is the legacy way; the new way is a pure Character3D (no controller) that
        // game.data's participants adopt / clone.
        if (hn) { if (s.enemy) hn->Make(TDWorld::CONTROLLER_AI, s.team>=0 ? s.team : 99); else if (s.player) hn->Make(TDWorld::CONTROLLER_LOCAL, s.team>=0 ? s.team : 0); }
        n->noBatch = s.noBatch || runtime;    // a node made after the static batch was baked must not be batched
        n->inheritRotation = s.inheritRotation;
        copyStr(n->attachNode, sizeof(n->attachNode), std::string(s.attachNode));
        copyStr(n->attachBone, sizeof(n->attachBone), std::string(s.attachBone));
        if (s.attachNode[0]) n->noBatch = true;   // it moves with another node
        if (hn) n->noBatch = true;                // characters move and animate: never batched
        if (mn) mn->visible = s.render;
        n->transform.position.x=s.pos[0]; n->transform.position.y=s.pos[1]; n->transform.position.z=s.pos[2];
        n->transform.rotation.x=s.rot[0]; n->transform.rotation.y=s.rot[1]; n->transform.rotation.z=s.rot[2];
        n->transform.scale.x=s.scale[0]; n->transform.scale.y=s.scale[1]; n->transform.scale.z=s.scale[2];

        // ── Mesh: the node's declared type decides what is loaded ────────────
        if (k==SceneType::Cube || k==SceneType::Capsule) {
            if (s.mesh[0]) LOGW("Scene: %s '%s' is a built-in primitive; its <Mesh3D src='%s'> is ignored",
                                k==SceneType::Cube ? "Cube3D" : "Capsule3D", s.name, s.mesh);
            if (k==SceneType::Cube) loadCube(n, s.color[0], s.color[1], s.color[2]);
            else                    loadCapsule(n, s.color[0], s.color[1], s.color[2]);
        } else if (k==SceneType::Quad) {
            if (s.mesh[0]) LOGW("Scene: Quad3D '%s' is a built-in primitive; its <MeshInstance> is ignored", s.name);
            loadQuad(n, s.color[0], s.color[1], s.color[2], s.quadSize[0], s.quadSize[1]);
        } else if (s.mesh[0]) {
            const char* dot = strrchr(s.mesh,'.');
            const bool useGLTF = dot && (!strcasecmp(dot,".gltf")||!strcasecmp(dot,".glb"));
            if (!onGLThread()) {
                // A script's Instantiate() runs on the simulation thread, which owns no GL context: the VBOs and textures would not be
                // created (a white, unskinned model). The GL thread loads the mesh and applies the rig (flushPendingGLWork).
                requestSpawnMesh(n->id, s.mesh, s.pivotCenter, s.rig);
            } else if (useGLTF) {
                gGltfPivotCenter = s.pivotCenter; loadGLTF(n, s.mesh); gGltfPivotCenter = false;
                if (animatorOf(n)) applyRigToNode(n, s.rig);      // alpha:rig (empty = the default rig): the clips of the character
            } else loadMesh(n, s.mesh);
        }
        if (hn) {
            if (s.hp>=0) hn->hp = s.hp;
            if (s.col.type == ParsedCollision::Capsule) { hn->radius = s.col.radius; hn->height = s.col.height; }
            // <Character3D alpha:stepUp / alpha:skinWidth> (was engine_config.toml "player"). skinWidth is one engine-wide gap: the last character that writes it sets it.
            if (s.skinWidth != kUnset && s.skinWidth > 0.002f) { gSettings.physics.skinWidth = s.skinWidth; gSkinWidth = s.skinWidth; }
            if (s.stepUp    != kUnset) gSettings.physics.stepUp = s.stepUp;
            hn->stepOffset = gSettings.physics.stepUp;
            LOGW("[Character] '%s' root capsule r=%.2f h=%.2f stepUp=%.2f", n->name, hn->radius, hn->height, hn->stepOffset);
        }

        // ── Attach the collider ──────────────────────────────────────────────
        if (s.col.type != ParsedCollision::None) {
            if (!cn) {
                LOGW("Scene: '%s' is a %s and cannot have a collider - use Collision3D / StaticBody3D / Character3D", s.name, n->type->name);
            } else {
                cn->collider.center.x=s.col.center[0];
                cn->collider.center.y=s.col.center[1];
                cn->collider.center.z=s.col.center[2];
                switch (s.col.type) {
                case ParsedCollision::Box:
                    cn->collider.shape=TDWorld::ColliderShape::Box;
                    cn->collider.size.x=s.col.size[0]; cn->collider.size.y=s.col.size[1]; cn->collider.size.z=s.col.size[2];
                    break;
                case ParsedCollision::Sphere:
                    cn->collider.shape=TDWorld::ColliderShape::Sphere; cn->collider.radius=s.col.radius; break;
                case ParsedCollision::Capsule:
                    cn->collider.shape=TDWorld::ColliderShape::Capsule; cn->collider.radius=s.col.radius; cn->collider.height=s.col.height; break;
                case ParsedCollision::Mesh:
                    cn->collider.shape=TDWorld::ColliderShape::Mesh;
                    if (!mn || mn->meshIdx < 0) { LOGE("Scene: <MeshCollider3D> on '%s' but the node has no mesh to take triangles from", s.name); problems++; }
                    break;
                default: break;
                }
                cn->collider.owner      = n;
                cn->collider.worldPos   = TDWorld::Vector3(n->transform.position.x,n->transform.position.y,n->transform.position.z);
                cn->collider.worldScale = TDWorld::Vector3(n->transform.scale.x,n->transform.scale.y,n->transform.scale.z);
                cn->collider.isTrigger  = s.col.trigger;
                // layers: character root capsule = "character" (collides with the world only); everything else = "default" (collides with all)
                cn->collider.layer = s.col.layer >= 0 ? s.col.layer : (hn ? TDWorld::kLayerCharacter : TDWorld::kLayerDefault);
                cn->collider.mask  = s.col.maskSet ? s.col.mask : (hn ? (1 << TDWorld::kLayerDefault) : -1);
                cn->hasCollider = true;
                // Only STATIC box / sphere / capsule colliders go into the CollisionWorld. A character's capsule is handled by
                // its own scripts (registering it would make the player collide with its OWN capsule), and a mesh collider
                // lives in the world-triangle cache instead (WorldCollision.cpp).
                if (!hn && s.col.type != ParsedCollision::Mesh) {
                    TDWorld::GetCollisionWorld().Register(&cn->collider);
                    LOGI("  [Collision] Registered '%s' shape=%d", s.name, (int)cn->collider.shape);
                }
            }
        } else if (cn && !hn && k!=SceneType::Collision && (k==SceneType::StaticBody)) {
            LOGW("Scene: StaticBody3D '%s' has no collider child: it will NOT collide (add <MeshCollider3D/>, <BoxCollider3D/> ...)", s.name);
        }

        queueNodeScripts(n->id, s);
        if (k==SceneType::UI) gPendingUi.push_back({n->id, s.name, s.ui, s.showOnLoad, s.sortOrder, s.worldSpace, s.inlineUi, s.overlayCanvas, s.persistentCanvas});

        // Prime interpolation at spawn - prevents first-frame teleport pop
        if (cn) cn->body.InitState(TDWorld::Vector3(n->transform.position.x,n->transform.position.y,n->transform.position.z),
                                   TDWorld::Vector3(n->transform.rotation.x,n->transform.rotation.y,n->transform.rotation.z));
        if (!s.enabled) setNodeActive(n, false);                // alpha:enable="false": starts switched off
        nodeCount++;
    }

    // =========================================================================
    // Verification: is every node drawn with the mesh its scene element declared?
    // =========================================================================
    for (int i=0;i<N;i++) {
        Node3D* n = spawned[i]; if (!n) continue;
        const SceneNodeDesc& s = D[i];
        const Mesh3D* mn = as<Mesh3D>(n);
        const bool wantsMesh = s.mesh[0] || s.kind==SceneType::Cube || s.kind==SceneType::Capsule || s.kind==SceneType::Quad;
        if (!mn) {
            if (wantsMesh) { LOGE("Scene: '%s' is a plain %s but asks for a mesh ('%s')", s.name, n->type->name, s.mesh); problems++; }
            LOGI("  [Node] %-14s %-13s no mesh", s.name, n->type->name);
            continue;
        }
        const bool loaded = mn->meshIdx >= 0 && mn->meshIdx < gMeshCount;
        if (wantsMesh && !loaded && !spawnMeshPending(n->id)) { LOGE("Scene: '%s' (%s) FAILED to load its %s '%s' - it will not be drawn", s.name, n->type->name, expectedMeshKind(s.kind), s.mesh); problems++; }
        if (!wantsMesh && s.kind==SceneType::Mesh) LOGW("Scene: Mesh3D '%s' has no <Mesh3D alpha:src> and draws nothing", s.name);
        if (as<Character3D>(n) && loaded && !animatorOf(n) && s.rig[0])
            LOGW("Scene: Character3D '%s' asked for rig '%s' but its mesh has no skeleton", s.name, s.rig);
        const Collision3D* cn = as<Collision3D>(n);
        LOGI("  [Node] %-14s pos=(%.2f,%.2f,%.2f) rot=(%.1f,%.1f,%.1f) scale=(%.2f,%.2f,%.2f)", s.name,
             n->transform.position.x, n->transform.position.y, n->transform.position.z,
             n->transform.rotation.x, n->transform.rotation.y, n->transform.rotation.z,
             n->transform.scale.x, n->transform.scale.y, n->transform.scale.z);
        LOGI("  [Node] %-14s %-13s mesh=%s%s%s verts=%d collider=%s visible=%d batch=%s parentId=%d",
             s.name, n->type->name, loaded ? "ok" : "NONE", s.mesh[0] ? " " : "", s.mesh,
             loaded ? gMeshes[mn->meshIdx].vertCount : 0,
             (cn && cn->hasCollider) ? (cn->collider.shape==TDWorld::ColliderShape::Box ? "Box" : cn->collider.shape==TDWorld::ColliderShape::Sphere ? "Sphere" :
                                        cn->collider.shape==TDWorld::ColliderShape::Capsule ? "Capsule" : "Mesh") : "none",
             (int)mn->visible, n->noBatch ? "no" : "static", n->parentId);
    }
    if (problems) LOGE("Scene '%s': %d node(s) do not match what the scene file declares - see the lines above", label, problems);
    InvalidateWorldTriCache();
    SpawnResult r; r.nodes = nodeCount; r.problems = problems; r.spawned = std::move(spawned);
    return r;
}

Node3D* instantiatePrefab(const char* assetPath, const char* name, const float* pos, const float* rotDeg, Node3D* parent)
{
    if (!assetPath || !assetPath[0]) return nullptr;
    std::vector<SceneNodeDesc> D; std::vector<std::string> warn;
    const int root = expandPrefabFile(XmlAttrs::assetPath(assetPath), readAssetText, D, -1, name, pos, rotDeg, nullptr, warn);
    for (const auto& w : warn) LOGW("Prefab '%s': %s", assetPath, w.c_str());
    if (root < 0 || D.empty()) { LOGE("Prefab '%s' could not be instantiated", assetPath); return nullptr; }
    SpawnResult r = spawnDescs(D, parent ? parent->id : -1, true, assetPath);
    return (root < (int)r.spawned.size()) ? r.spawned[root] : nullptr;
}

static LoadPhaseFn gLoadPhase = nullptr;
void setLoadPhase(LoadPhaseFn fn) { gLoadPhase = fn; }
static void phase(float f, const char* label) { if (gLoadPhase) gLoadPhase(f, label); }

bool loadScene(const char* sceneFile)
{
    std::string text;
    if (!readAssetText(sceneFile, text)) { LOGE("Scene missing: '%s'",sceneFile); return false; }
    const int sz = (int)text.size();
    phase(0.10f, "Scene file read");

    MiniXml::Document doc; std::string xmlErr;
    if (!doc.parse(text.data(), (size_t)sz, xmlErr)) { LOGE("Scene '%s': XML error, %s", sceneFile, xmlErr.c_str()); return false; }
    if (!ieq(doc.root.name, "AlphaScene")) LOGW("Scene '%s': root element is <%s>, expected <AlphaScene>", sceneFile, doc.root.name.c_str());

    std::vector<SceneNodeDesc> D;
    if (isSceneV2(doc.root)) {
        // version 2: <Resources> + <Scene>, alpha:transform, <MeshInstance>, <Script>, <UI>, <Instance> (prefabs)
        SceneDoc sd; std::string perr;
        if (!parseSceneV2(doc.root, readAssetText, sd, perr)) { LOGE("Scene '%s': %s", sceneFile, perr.c_str()); return false; }
        for (const auto& w : sd.warnings) LOGW("Scene '%s': %s", sceneFile, w.c_str());
        D = std::move(sd.nodes);
    } else {
        // version 1 (kept so older scene files still load): node trees with <Transform> / <Mesh3D alpha:src> children
        for (const auto& c : doc.root.children) {
            SceneType k;
            if (nodeTypeOf(c.name, k)) collectNodes(c, k, -1, D);
            else LOGW("Scene '%s': unknown element <%s> (line %d)", sceneFile, c.name.c_str(), c.line);
        }
    }
    phase(0.30f, "Scene parsed");
    SpawnResult res = spawnDescs(D, -1, false, sceneFile);
    phase(0.65f, "Assets prepared");
    LOGI("loadScene '%s' -> %d nodes", sceneFile, res.nodes);
    return res.nodes>0;
}

}  // namespace TDWorld
