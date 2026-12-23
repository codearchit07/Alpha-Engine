// world/SceneParseV2.cpp  --  version-2 scene files -> SceneNodeDesc list (see SceneParseV2.h for the format). Pure parsing, host-testable.
#include "world/SceneParseV2.h"
#include "loaders/XmlAttrs.h"
#include "world/Layers.h"
#include <map>
#include <stdio.h>

using namespace XmlAttrs;

namespace TDWorld {
namespace {

struct Res { std::string kind, src; const MiniXml::Element* elem = nullptr; };
using ResMap = std::map<std::string, Res>;

struct Ctx {
    ResMap res;
    const TextReader* read = nullptr;
    std::vector<std::string>* warn = nullptr;
    int depth = 0;                                       // prefab nesting
    void w(const std::string& m) { if (warn) warn->push_back(m); }
};

void put(char* dst, size_t cap, const std::string& s) { strncpy(dst, s.c_str(), cap - 1); dst[cap - 1] = 0; }

bool nodeKind(const std::string& t, SceneType& k) {
    static const struct { const char* n; SceneType k; } T[] = {
        {"Node3D",SceneType::Generic},{"NodeObject",SceneType::Generic},{"Mesh3D",SceneType::Mesh},{"Quad3D",SceneType::Quad},{"Collision3D",SceneType::Collision},
        {"StaticBody3D",SceneType::StaticBody},{"Cube3D",SceneType::Cube},{"Capsule3D",SceneType::Capsule},
        {"Character3D",SceneType::Character},{"Camera3D",SceneType::Camera},{"Line3D",SceneType::Line} };
    for (const auto& e : T) if (ieq(t, e.n)) { k = e.k; return true; }
    return false;
}
// Elements the XML UI inflater knows (view/XmlInflater.h). Nested in a 3D node they are a world-space canvas.
bool isViewTag(const std::string& t) {
    static const char* V[] = {"LinearLayout","Layout","FrameLayout","TextView","Button","ProgressBar",
                              "ImageView","ScrollView","Switch","Slider","Checkbox","EditText","Joystick"};
    for (const char* v : V) if (ieq(t, v)) return true;
    return false;
}
std::string xmlEsc(const std::string& s) {
    std::string o; for (char ch : s) { if (ch=='&') o+="&amp;"; else if (ch=='<') o+="&lt;"; else if (ch=='"') o+="&quot;"; else o+=ch; } return o;
}
std::string toXml(const MiniXml::Element& e) {
    std::string o = "<" + e.name;
    for (const auto& a : e.attrs) o += " " + a.first + "=\"" + xmlEsc(a.second) + "\"";
    if (e.children.empty() && e.text.empty()) return o + "/>";
    o += ">" + xmlEsc(e.text);
    for (const auto& ch : e.children) o += toXml(ch);
    return o + "</" + e.name + ">";
}
bool isCanvasTag(const std::string& t) { return ieq(t, "Canvas") || ieq(t, "UI"); }   // <UI> is the old spelling of <Canvas>
bool colliderKind(const std::string& t, ParsedCollision::Type& out) {
    if (ieq(t, "BoxCollider3D"))     { out = ParsedCollision::Box;     return true; }
    if (ieq(t, "SphereCollider3D"))  { out = ParsedCollision::Sphere;  return true; }
    if (ieq(t, "CapsuleCollider3D")) { out = ParsedCollision::Capsule; return true; }
    if (ieq(t, "MeshCollider3D") || ieq(t, "QuadCollider3D")) { out = ParsedCollision::Mesh; return true; }   // a quad's own two triangles
    return false;
}

// "@id/x" -> the resource's src; anything else is taken as a direct path. "" if the reference does not resolve.
std::string resolve(Ctx& c, const std::string& raw, const char* what, int line) {
    if (raw.empty()) return "";
    if (isRef(raw)) {
        auto it = c.res.find(idOf(raw));
        if (it == c.res.end()) { c.w("line " + std::to_string(line) + ": " + what + " '" + raw + "' is not declared in <Resources>"); return ""; }
        return it->second.src;
    }
    return assetPath(raw);
}

void addScript(SceneNodeDesc& nd, const MiniXml::Element& e, Ctx& c) {
    const std::string src = str(e, "src");
    if (src.empty()) { c.w("line " + std::to_string(e.line) + ": <Script> needs alpha:src"); return; }
    SceneScript sc;
    sc.path = scriptPath(src);
    sc.role = str(e, "role");
    if (!sc.role.empty() && sc.role != "local" && sc.role != "ai") { c.w("line " + std::to_string(e.line) + ": alpha:role must be local or ai, got '" + sc.role + "'"); sc.role.clear(); }
    for (const auto& p : e.children) {
        if (!ieq(p.name, "Param")) { c.w("line " + std::to_string(p.line) + ": unknown element <" + p.name + "> inside <Script>"); continue; }
        if (!has(p, "name")) { c.w("line " + std::to_string(p.line) + ": <Param> needs alpha:name"); continue; }
        sc.params.emplace_back(str(p, "name"), str(p, "value"));
    }
    for (const auto& s : nd.scripts) if (s.path == sc.path && s.role == sc.role) return;      // listed twice: once
    nd.scripts.push_back(std::move(sc));
}

void fillNode(const MiniXml::Element& e, SceneNodeDesc& nd, SceneType kind, int index, Ctx& c) {
    nd.kind = kind; nd.line = e.line;
    if (has(e, "id")) put(nd.sid, sizeof(nd.sid), idOf(str(e, "id")));
    if (has(e, "name")) { put(nd.name, sizeof(nd.name), str(e, "name")); nd.nameSet = true; }
    else if (nd.sid[0]) { put(nd.name, sizeof(nd.name), nd.sid); nd.nameSet = true; }
    else snprintf(nd.name, sizeof(nd.name), "Node_%d", index);

    nd.hp = integer(e, "hp", -1); nd.team = integer(e, "team", -1);
    nd.render = boolean(e, "visible", true);
    nd.enabled = boolean(e, "enable", true);
    nd.noBatch = boolean(e, "noBatch", false);
    nd.inheritRotation = boolean(e, "inheritRotation", true);
    if (has(e, "color")) floats(str(e, "color"), nd.color, 3);
    if (kind == SceneType::Line) {              // <Line3D alpha:points alpha:width alpha:color ...>: kept as text, parsed by applyLineAttrs()
        for (const auto& a : e.attrs) {
            const char* k = a.first.c_str();
            if (const char* col = strrchr(k, ':')) k = col + 1;
            if (!strcmp(k, "texture")) { nd.lineAttrs.emplace_back(k, resolve(c, a.second, "line texture", e.line)); continue; }
            nd.lineAttrs.emplace_back(k, a.second);
        }
    }
    if (has(e, "size"))  floats(str(e, "size"), nd.quadSize, 2);
    if (has(e, "attachTo"))   put(nd.attachNode, sizeof(nd.attachNode), str(e, "attachTo"));
    if (has(e, "attachBone")) { put(nd.attachBone, sizeof(nd.attachBone), str(e, "attachBone")); nd.noBatch = true; }   // it follows a bone: it moves
    if (has(e, "parent"))     put(nd.parentName, sizeof(nd.parentName), str(e, "parent"));
    if (has(e, "source"))     put(nd.lgt, sizeof(nd.lgt), assetPath(str(e, "source")));
    if (kind == SceneType::UI) {                                    // <Canvas>: screen-space overlay, the only render mode there is so far
        const std::string rm = str(e, "renderMode", "ScreenSpaceOverlay");
        if (ieq(rm, "WorldSpace")) nd.worldSpace = true;          // child of its parent node, anchored to it in the world
        else if (!ieq(rm, "ScreenSpaceOverlay")) c.w("line " + std::to_string(e.line) + ": renderMode '" + rm + "' is not supported; the canvas is a ScreenSpaceOverlay");
        nd.sortOrder = integer(e, "sortOrder", 0);
        nd.showOnLoad = boolean(e, "show", false);
        nd.overlayCanvas = boolean(e, "overlay", false);
        nd.persistentCanvas = boolean(e, "persistent", false);
    }
    if (has(e, "ui")) {
        std::string p = resolve(c, str(e, "ui").find('/') == std::string::npos ? "@id/" + str(e, "ui") : str(e, "ui"), "canvas", e.line);
        put(nd.ui, sizeof(nd.ui), p);
    }
    if (kind == SceneType::Character) {
        if (has(e, "skinWidth")) nd.skinWidth = num(e, "skinWidth", 0.03f);
        if (has(e, "stepUp"))    nd.stepUp    = num(e, "stepUp", 0.5f);
    }
    if (kind == SceneType::Camera) {
        if (has(e, "fovDefault"))  nd.camFov         = num(e, "fovDefault", 0.8f);
        if (has(e, "distance"))    nd.camDistance    = num(e, "distance", 1.3f);
        if (has(e, "rightOffset")) nd.camRightOffset = num(e, "rightOffset", 0.2f);
        if (has(e, "eyeHeight"))   nd.camEyeHeight   = num(e, "eyeHeight", 3.0f);
        if (has(e, "maxPitch"))    nd.camMaxPitch    = num(e, "maxPitch", 1.3f);
        if (has(e, "minPitch"))    nd.camMinPitch    = num(e, "minPitch", -1.3f);
    }
    const std::string ctl = str(e, "controller");
    if (ctl == "local") nd.player = true; else if (ctl == "ai") nd.enemy = true;
    if (has(e, "transform") && !transform3D(str(e, "transform"), nd.pos, nd.rot, nd.scale))
        c.w("line " + std::to_string(e.line) + ": '" + str(e, "transform") + "' is not Transform3D(px,py,pz[,rx,ry,rz[,sx,sy,sz]])");

    for (const auto& ch : e.children) {
        ParsedCollision::Type ct; SceneType ck;
        if (ieq(ch.name, "MeshInstance")) {
            std::string m = resolve(c, has(ch, "mesh") ? str(ch, "mesh") : str(ch, "src"), "mesh", ch.line);
            if (nd.mesh[0] && !m.empty()) c.w("line " + std::to_string(ch.line) + ": '" + std::string(nd.name) + "' has more than one <MeshInstance>; the last one wins");
            if (!m.empty()) put(nd.mesh, sizeof(nd.mesh), m);
            if (has(ch, "rig")) put(nd.rig, sizeof(nd.rig), str(ch, "rig"));
            if (has(ch, "pivot")) {
                const std::string pv = str(ch, "pivot");
                if (ieq(pv, "center")) nd.pivotCenter = true;
                else if (!ieq(pv, "origin") && !ieq(pv, "ground")) c.w("line " + std::to_string(ch.line) + ": alpha:pivot='" + pv + "' is not center|origin");
            }
            if (has(ch, "visible")) { nd.render = boolean(ch, "visible", true); nd.meshVisibleSet = true; }
        }
        else if (ieq(ch.name, "Script")) addScript(nd, ch, c);
        else if (ieq(ch.name, "Transform")) {                       // the version-1 spelling still works
            if (has(ch, "position")) floats(str(ch, "position"), nd.pos, 3);
            if (has(ch, "rotation")) floats(str(ch, "rotation"), nd.rot, 3);
            if (has(ch, "scale"))    floats(str(ch, "scale"), nd.scale, 3);
        }
        else if (colliderKind(ch.name, ct)) {
            if (nd.col.type != ParsedCollision::None) c.w("line " + std::to_string(ch.line) + ": '" + std::string(nd.name) + "' has more than one collider; the last one wins");
            nd.col.type = ct;
            if (has(ch, "size"))   floats(str(ch, "size"), nd.col.size, 3);
            if (has(ch, "radius")) nd.col.radius = num(ch, "radius", nd.col.radius);
            if (has(ch, "height")) nd.col.height = num(ch, "height", nd.col.height);
            if (has(ch, "center")) floats(str(ch, "center"), nd.col.center, 3);
            nd.col.trigger = boolean(ch, "trigger", false);
            if (has(ch, "layer") && !parseLayer(str(ch, "layer"), nd.col.layer))
                c.w("line " + std::to_string(ch.line) + ": alpha:layer='" + str(ch, "layer") + "' is not a layer (0..31, default, character, hitbox, projectile)");
            if (has(ch, "mask")) {
                if (parseLayerMask(str(ch, "mask"), nd.col.mask)) nd.col.maskSet = true;
                else c.w("line " + std::to_string(ch.line) + ": alpha:mask='" + str(ch, "mask") + "' is not a layer list (e.g. default,hitbox | all | none)");
            }
        }
        else if (nodeKind(ch.name, ck) || ieq(ch.name, "Instance") || isCanvasTag(ch.name) || isViewTag(ch.name)) { /* collected by collect() */ }
        else c.w("line " + std::to_string(ch.line) + ": unknown element <" + ch.name + "> inside '" + std::string(nd.name) + "'");
    }
}

int expandInstance(const MiniXml::Element& inst, int parent, std::vector<SceneNodeDesc>& D, Ctx& c);

int collect(const MiniXml::Element& e, SceneType kind, int parent, std::vector<SceneNodeDesc>& D, Ctx& c) {
    D.emplace_back();
    const int me = (int)D.size() - 1;
    D[me].parent = parent;
    fillNode(e, D[me], kind, me, c);
    for (const auto& ch : e.children) {
        SceneType ck;
        if (ieq(ch.name, "Instance"))      expandInstance(ch, me, D, c);
        else if (isCanvasTag(ch.name))       collect(ch, SceneType::UI, me, D, c);
        else if (nodeKind(ch.name, ck))    collect(ch, ck, me, D, c);
    }
    // Views written directly in the scene file.
    std::vector<const MiniXml::Element*> views;
    for (const auto& ch : e.children) if (isViewTag(ch.name)) views.push_back(&ch);
    if (!views.empty()) {
        if (kind == SceneType::UI) D[me].inlineUi = toXml(e);       // views inside a <Canvas>: the canvas itself, inflated from the text
        else {                                                      // views inside a 3D node: an implicit WorldSpace canvas, a CHILD of this node
            MiniXml::Element cv; cv.name = "Canvas"; cv.line = views[0]->line;
            cv.attrs.push_back({"renderMode", "WorldSpace"});
            cv.attrs.push_back({"name", std::string(D[me].name) + "_UI"});
            for (const auto* v : views) cv.children.push_back(*v);
            const int ui = collect(cv, SceneType::UI, me, D, c);
            (void)ui;
        }
    }
    return me;
}

void readResources(const MiniXml::Element& resEl, Ctx& c) {
    for (const auto& r : resEl.children) {
        const std::string id = idOf(str(r, "id"));
        if (id.empty()) { c.w("line " + std::to_string(r.line) + ": <" + r.name + "> in <Resources> has no alpha:id"); continue; }
        Res x; x.kind = r.name; x.src = assetPath(str(r, "src")); x.elem = &r;
        if (c.res.count(id)) c.w("line " + std::to_string(r.line) + ": resource id '" + id + "' is declared twice; the last one wins");
        c.res[id] = x;
    }
}

// Expands the node children of `prefabEl` (a <Prefab> resource or the root of a prefab file) under `parent`.
// The instance root takes the name / transform / enable / visible of `overrideEl` (an <Instance>), if given.
int expandPrefabElement(const MiniXml::Element& prefabEl, const MiniXml::Element* overrideEl, int parent, std::vector<SceneNodeDesc>& D, Ctx& c,
                        const char* nameOverride, const float* pos, const float* rot, const float* scl) {
    if (c.depth >= 8) { c.w("prefab nesting deeper than 8 (a prefab that instances itself?)"); return -1; }
    Ctx lc = c; lc.depth = c.depth + 1;                               // a prefab may bring its own <Resources>
    for (const auto& ch : prefabEl.children) if (ieq(ch.name, "Resources")) readResources(ch, lc);

    std::vector<const MiniXml::Element*> roots;
    for (const auto& ch : prefabEl.children) { SceneType k; if (nodeKind(ch.name, k) || ieq(ch.name, "Instance") || isCanvasTag(ch.name)) roots.push_back(&ch); }
    if (roots.empty()) { c.w("prefab '" + prefabEl.name + "' has no node elements"); return -1; }

    const size_t base = D.size();
    int root = -1;
    if (roots.size() == 1) {
        SceneType k; const MiniXml::Element& r = *roots[0];
        if (ieq(r.name, "Instance")) root = expandInstance(r, parent, D, lc);
        else { SceneType kk = isCanvasTag(r.name) ? SceneType::UI : (nodeKind(r.name, k) ? k : SceneType::Generic); root = collect(r, kk, parent, D, lc); }
    } else {                                                           // several roots: an invisible group node carries the instance's name / transform
        D.emplace_back(); root = (int)D.size() - 1; D[root].parent = parent; D[root].kind = SceneType::Generic;
        put(D[root].name, sizeof(D[root].name), "PrefabGroup"); D[root].nameSet = true;
        for (const MiniXml::Element* r : roots) {
            SceneType k;
            if (ieq(r->name, "Instance")) expandInstance(*r, root, D, lc);
            else collect(*r, isCanvasTag(r->name) ? SceneType::UI : (nodeKind(r->name, k) ? k : SceneType::Generic), root, D, lc);
        }
    }
    if (root < 0) return -1;
    for (size_t i = base; i < D.size(); i++) D[i].sid[0] = 0;          // instances never claim an alpha:id: two instances would collide
    SceneNodeDesc& rd = D[root];
    if (overrideEl) {
        if (has(*overrideEl, "name")) { put(rd.name, sizeof(rd.name), str(*overrideEl, "name")); rd.nameSet = true; }
        if (has(*overrideEl, "transform") && !transform3D(str(*overrideEl, "transform"), rd.pos, rd.rot, rd.scale))
            c.w("line " + std::to_string(overrideEl->line) + ": bad transform on <Instance>");
        if (has(*overrideEl, "enable"))  rd.enabled = boolean(*overrideEl, "enable", true);
        if (has(*overrideEl, "visible")) rd.render  = boolean(*overrideEl, "visible", true);
        for (const auto& ch : overrideEl->children) if (ieq(ch.name, "Script")) addScript(rd, ch, c);
    }
    if (nameOverride && nameOverride[0]) { put(rd.name, sizeof(rd.name), nameOverride); rd.nameSet = true; }
    if (pos) for (int i = 0; i < 3; i++) rd.pos[i] = pos[i];
    if (rot) for (int i = 0; i < 3; i++) rd.rot[i] = rot[i];
    if (scl) for (int i = 0; i < 3; i++) rd.scale[i] = scl[i];
    return root;
}

int expandInstance(const MiniXml::Element& inst, int parent, std::vector<SceneNodeDesc>& D, Ctx& c) {
    const std::string raw = has(inst, "prefab") ? str(inst, "prefab") : str(inst, "src");
    if (raw.empty()) { c.w("line " + std::to_string(inst.line) + ": <Instance> needs alpha:prefab=\"@id/..\""); return -1; }
    if (!isRef(raw)) { c.w("line " + std::to_string(inst.line) + ": alpha:prefab must reference a <Prefab> resource (@id/...), got '" + raw + "'"); return -1; }
    auto it = c.res.find(idOf(raw));
    if (it == c.res.end() || !ieq(it->second.kind, "Prefab")) { c.w("line " + std::to_string(inst.line) + ": '" + raw + "' is not a <Prefab> in <Resources>"); return -1; }
    const Res& pr = it->second;
    if (pr.elem->children.empty() && has(*pr.elem, "src")) {            // file-backed prefab
        std::string text;
        if (!c.read || !(*c.read)(pr.src, text)) { c.w("prefab file '" + pr.src + "' could not be read"); return -1; }
        MiniXml::Document doc; std::string perr;
        if (!doc.parse(text.data(), text.size(), perr)) { c.w("prefab file '" + pr.src + "': XML error, " + perr); return -1; }
        return expandPrefabElement(doc.root, &inst, parent, D, c, nullptr, nullptr, nullptr, nullptr);
    }
    return expandPrefabElement(*pr.elem, &inst, parent, D, c, nullptr, nullptr, nullptr, nullptr);   // inline prefab
}

} // namespace

bool isSceneV2(const MiniXml::Element& root) {
    if (!ieq(root.name, "AlphaScene")) return false;
    if (ieq(str(root, "type"), "Scene")) return true;
    for (const auto& c : root.children) if (ieq(c.name, "Resources") || ieq(c.name, "Scene")) return true;
    return false;
}

bool parseSceneV2(const MiniXml::Element& root, const TextReader& read, SceneDoc& out, std::string& err) {
    Ctx c; c.read = &read; c.warn = &out.warnings;
    const MiniXml::Element* sceneEl = nullptr;
    for (const auto& ch : root.children) {
        if (ieq(ch.name, "Resources")) readResources(ch, c);
        else if (ieq(ch.name, "Scene") && !sceneEl) sceneEl = &ch;
    }
    if (!sceneEl) { err = "no <Scene> element inside <AlphaScene>"; return false; }
    out.name = str(*sceneEl, "name", str(root, "name").c_str());
    for (const auto& ch : sceneEl->children) {
        SceneType k;
        if (ieq(ch.name, "SkyBox")) {
            out.nodes.emplace_back(); SceneNodeDesc& nd = out.nodes.back();
            nd.kind = SceneType::Sky; nd.isSky = true; nd.render = false; nd.line = ch.line;
            put(nd.name, sizeof(nd.name), "SkyBox"); nd.nameSet = true;
            std::string p = resolve(c, has(ch, "texture") ? str(ch, "texture") : str(ch, "src"), "sky texture", ch.line);
            if (p.empty()) c.w("line " + std::to_string(ch.line) + ": <SkyBox> has no usable alpha:texture");
            put(nd.sky, sizeof(nd.sky), p);
        }
        else if (ieq(ch.name, "Environment")) {
            // <Environment alpha:config="Environment"/>: the look of the scene (sun, ambient, fog, sky, grading) from assets/Environment.toml.
            // `config` is a name (-> res://<name>.toml) or a full res:// / assets:// path.
            out.nodes.emplace_back(); SceneNodeDesc& nd = out.nodes.back();
            nd.kind = SceneType::Sky; nd.isEnv = true; nd.render = false; nd.line = ch.line;
            put(nd.name, sizeof(nd.name), "Environment"); nd.nameSet = true;
            std::string cfg = has(ch, "config") ? str(ch, "config") : std::string("Environment");
            if (cfg.find("://") == std::string::npos) cfg = "res://" + cfg;
            if (cfg.size() < 5 || cfg.compare(cfg.size() - 5, 5, ".toml") != 0) cfg += ".toml";
            put(nd.env, sizeof(nd.env), cfg);
        }
        else if (ieq(ch.name, "Light3D")) { out.nodes.emplace_back(); SceneNodeDesc& nd = out.nodes.back(); fillNode(ch, nd, SceneType::Light, (int)out.nodes.size() - 1, c); }
        else if (ieq(ch.name, "Instance")) expandInstance(ch, -1, out.nodes, c);
        else if (isCanvasTag(ch.name))       collect(ch, SceneType::UI, -1, out.nodes, c);
        else if (nodeKind(ch.name, k))     collect(ch, k, -1, out.nodes, c);
        else c.w("line " + std::to_string(ch.line) + ": unknown element <" + ch.name + "> in <Scene>");
    }
    return true;
}

} // namespace TDWorld

namespace TDWorld {
// Runtime instancing (Scene.InstantiatePrefab): a prefab FILE straight into descriptions, no <Instance> element involved.
int expandPrefabFile(const std::string& assetPath_, const TextReader& read, std::vector<SceneNodeDesc>& nodes, int parent,
                     const char* overrideName, const float* pos, const float* rot, const float* scl, std::vector<std::string>& warnings) {
    std::string text;
    if (!read(assetPath_, text)) { warnings.push_back("prefab file '" + assetPath_ + "' could not be read"); return -1; }
    MiniXml::Document doc; std::string err;
    if (!doc.parse(text.data(), text.size(), err)) { warnings.push_back("prefab file '" + assetPath_ + "': XML error, " + err); return -1; }
    Ctx c; c.read = &read; c.warn = &warnings;
    return expandPrefabElement(doc.root, nullptr, parent, nodes, c, overrideName, pos, rot, scl);
}
} // namespace TDWorld
