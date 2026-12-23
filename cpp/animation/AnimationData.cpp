// =============================================================================
// engine/AnimationData.cpp
// =============================================================================
#define TAG "AnimData"
#include "animation/AnimationData.h"
#include "foundation/MiniJson.h"
#include "foundation/DataObjectList.h"
#include "io/FileSystem.h"
#include "render/RenderAPI.h"
#include "animation/Animation3D.h"
#include <android/log.h>
#include <cstring>

#ifndef LOGI
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#  define LOGI(...) ((void)0)
#  define LOGW(...) Log_write(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#  define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)
#endif

namespace AnimData {

struct ClipDef {
    std::string name, file, source;
    bool  loop  = true;
    float speed = 1.f;
    int   transMode = 0;       // 0 root only (default), 1 all, 2 none — see loaders/GltfLoader.h "Retargeting"
    bool  useScale  = false;   // use the file's scale channels
    int   rotMode   = 0;       // 0 retarget rotations in world space (default), 1 copy local rotations
    // Blending (transitions between clips):
    bool  blending  = true;                  // false = this clip always hard-cuts in/out
    std::vector<std::string> withAnim;       // only blend with these clips (empty = any clip)
    float blendTime = 0.2f;                  // seconds of the fade into this clip

    // ── Layering / additive (rig "layers" + clip "layer" / "additive") ─────────
    std::string layer;          // "" = base layer (whole body, the old behaviour)
    bool  additiveSet = false;  // true = "additive" was given on the CLIP itself
    bool  additiveVal = false;  // ...and this is its value (overrides the layer's default)
};
struct LayerDef {
    std::string name;
    std::vector<std::string> boneMask;   // bone(s) this layer's clips affect (+ everything under them)
    bool additive = false;               // default for clips on this layer (a clip can override with "additive")
};
struct Rig {
    std::string name;
    std::vector<ClipDef>  clips;
    std::vector<LayerDef> layers;
    std::vector<std::pair<std::string, std::vector<std::string>>> states;
};

static std::vector<Rig> gRigs;
static int gDefaultRig = -1;
static std::vector<std::pair<int,int>> gApplied;    // (meshIdx, rigId) pairs already loaded

int findRig(const char* name) {
    if (!name || !name[0]) return gDefaultRig;
    for (size_t i = 0; i < gRigs.size(); i++) if (gRigs[i].name == name) return (int)i;
    return -1;
}
int defaultRig() { return gDefaultRig; }
const char* rigName(int id) { return (id >= 0 && id < (int)gRigs.size()) ? gRigs[id].name.c_str() : ""; }

const std::vector<std::string>* stateClips(int rigId, const char* state) {
    if (rigId < 0 || rigId >= (int)gRigs.size() || !state) return nullptr;
    for (const auto& kv : gRigs[rigId].states) if (kv.first == state) return &kv.second;
    return nullptr;
}

bool load(const char* dir) {
    gRigs.clear(); gApplied.clear(); gDefaultRig = -1;
    // Every assets/<dir>/<Name>.toml is one rig (a DataObject). Build the tree the code below reads: { rigs: { Name: {...} }, defaultRig }.
    mj::Value root; root.t = mj::Type::Obj;
    mj::Value rigsObj; rigsObj.t = mj::Type::Obj;
    std::string defaultName;
    for (const std::string& name : DataObject_List(dir)) {
        const std::string path = std::string("res://") + dir + "/" + name + ".toml";
        char* buf = nullptr; int sz = 0;
        if (!FileSystem::readFile(path.c_str(), &buf, &sz)) { LOGE("cannot read '%s'", path.c_str()); continue; }
        mtoml::Result tr; bool ok = mtoml::parse(std::string(buf, (size_t)sz), tr);
        FileSystem::freeBuffer(buf);
        if (!ok) { LOGE("'%s': %s", path.c_str(), tr.err.c_str()); continue; }
        if (mj::getBool(&tr.root, "default", false)) defaultName = name;
        rigsObj.keys.push_back(name); rigsObj.vals.push_back(tr.root);
    }
    root.keys.push_back("rigs"); root.vals.push_back(rigsObj);
    root.keys.push_back("defaultRig"); { mj::Value dv; dv.t = mj::Type::Str; dv.s = defaultName; root.vals.push_back(dv); }
    const char* resPath = dir;

    const mj::Value* rigs = root.get("rigs");
    if (rigs && rigs->isObj()) {
        for (size_t i = 0; i < rigs->keys.size(); i++) {
            const mj::Value& rv = rigs->vals[i];
            Rig r; r.name = rigs->keys[i];
            if (const mj::Value* cs = rv.get("clips")) {
                for (const mj::Value& c : cs->a) {
                    ClipDef d;
                    d.name   = mj::getStr(&c, "name", "");
                    d.file   = mj::getStr(&c, "file", "");
                    d.source = mj::getStr(&c, "source", "");
                    d.loop   = mj::getBool(&c, "loop", true);
                    d.speed  = (float)mj::getNum(&c, "speed", 1.0);
                    const char* tm = mj::getStr(&c, "translation", "root");
                    d.transMode = !strcmp(tm, "all") ? 1 : (!strcmp(tm, "none") ? 2 : 0);
                    d.useScale  = mj::getBool(&c, "scale", false);
                    d.rotMode   = !strcmp(mj::getStr(&c, "rotation", "retarget"), "local") ? 1 : 0;
                    d.blending  = mj::getBool(&c, "blending", true);
                    d.blendTime = (float)mj::getNum(&c, "blendTime", 0.2);
                    d.layer = mj::getStr(&c, "layer", "");
                    if (c.get("additive")) { d.additiveSet = true; d.additiveVal = mj::getBool(&c, "additive", false); }
                    if (const mj::Value* wa = c.get("withAnimation")) {
                        auto add = [&](const std::string& raw) {
                            // forgiving: trim spaces / stray commas ("Shoot," -> "Shoot")
                            size_t b0 = raw.find_first_not_of(" \t,"), b1 = raw.find_last_not_of(" \t,");
                            if (b0 != std::string::npos) d.withAnim.push_back(raw.substr(b0, b1 - b0 + 1));
                        };
                        if (wa->isStr()) add(wa->s);
                        else for (const mj::Value& e : wa->a) if (e.isStr()) add(e.s);
                    }
                    if (!mj::getBool(&c, "enabled", true)) continue;      // kept in the file, not loaded
                    if (d.name.empty()) { LOGW("rig '%s': clip without a name skipped", r.name.c_str()); continue; }
                    r.clips.push_back(d);
                }
            }
            if (const mj::Value* ls = rv.get("layers")) {
                for (const mj::Value& lv : ls->a) {
                    LayerDef ld;
                    ld.name = mj::getStr(&lv, "name", "");
                    ld.additive = mj::getBool(&lv, "additive", false);
                    if (const mj::Value* bm = lv.get("boneMask")) {
                        if (bm->isStr()) ld.boneMask.push_back(bm->s);
                        else for (const mj::Value& e : bm->a) if (e.isStr()) ld.boneMask.push_back(e.s);
                    }
                    if (ld.name.empty() || ld.boneMask.empty()) { LOGW("rig '%s': layer needs a name and a boneMask — skipped", r.name.c_str()); continue; }
                    if ((int)r.layers.size() >= Anim3D::MAX_ANIM_LAYERS) { LOGW("rig '%s': more than %d layers — '%s' ignored", r.name.c_str(), Anim3D::MAX_ANIM_LAYERS, ld.name.c_str()); continue; }
                    r.layers.push_back(ld);
                }
            }
            if (const mj::Value* st = rv.get("states")) {
                for (size_t k = 0; k < st->keys.size(); k++) {
                    std::vector<std::string> names;
                    const mj::Value& sv = st->vals[k];
                    if (sv.isStr()) names.push_back(sv.s);
                    else for (const mj::Value& e : sv.a) if (e.isStr()) names.push_back(e.s);
                    r.states.push_back({ st->keys[k], names });
                }
            }
            gRigs.push_back(r);
        }
    }
    gDefaultRig = findRig(mj::getStr(&root, "defaultRig", ""));
    if (gDefaultRig < 0 && !gRigs.empty()) gDefaultRig = 0;
    LOGI("'%s': %d rig(s), default='%s'", resPath, (int)gRigs.size(), rigName(gDefaultRig));
    return true;
}

// Copy / update mesh-animator clips into the node's own animator. Clips that
// share the same keyframe buffer are the same clip (renamed / re-tuned on the
// mesh after the node copy was made), others are appended.
static void syncNodeClips(Anim3D::Animator* node, const Anim3D::Animator* mesh) {
    for (int c = 0; c < mesh->clipCount; c++) {
        const Anim3D::AnimClip& src = mesh->clips[c];
        bool found = false;
        for (int k = 0; k < node->clipCount; k++) {
            if (node->clips[k].keys == src.keys) {
                strncpy(node->clips[k].name, src.name, sizeof(node->clips[k].name) - 1);
                node->clips[k].fps  = src.fps;
                node->clips[k].loop = src.loop;
                node->clips[k].noBlend   = src.noBlend;                 // blending rules
                node->clips[k].blendTime = src.blendTime;
                node->clips[k].withCount = src.withCount;
                memcpy(node->clips[k].withAnim, src.withAnim, sizeof(src.withAnim));
                node->clips[k].layerIdx  = src.layerIdx;
                node->clips[k].additive  = src.additive;
                found = true; break;
            }
        }
        if (!found && node->clipCount < Anim3D::MAX_CLIPS) node->clips[node->clipCount++] = src;
    }
}

// Copies each configured layer's NAME/MASK/ADDITIVE from the mesh animator (where
// engine/AnimationData configures them once, per rig) onto the node's own animator —
// its playback state (clipIdx, weight, ...) is left alone, so this is safe to call
// every time a rig is (re-)applied without disturbing anything already playing.
static void syncNodeLayers(Anim3D::Animator* node, const Anim3D::Animator* mesh) {
    for (int L = 0; L < Anim3D::MAX_ANIM_LAYERS; L++) {
        const Anim3D::AnimLayer& src = mesh->layers[L];
        if (!src.configured) continue;
        Anim3D::AnimLayer& dst = node->layers[L];
        if (dst.configured && !strcmp(dst.name, src.name)) continue;   // already synced
        strncpy(dst.name, src.name, sizeof(dst.name) - 1);
        dst.additive = src.additive;
        memcpy(dst.included, src.included, sizeof(src.included));
        dst.configured = true;
    }
}

void forgetApplied() { gApplied.clear(); }

void applyToMesh(int meshIdx, Anim3D::Animator* nodeAnimator, const char* rigNameStr, const char* label) {
    if (!nodeAnimator) { LOGW("rig '%s' for '%s': the node has no animator (the mesh has no skin?): it stays in its bind pose (T-pose)", rigNameStr ? rigNameStr : "", label ? label : "?"); return; }
    int rig = findRig(rigNameStr);
    if (rig < 0) { if (rigNameStr && rigNameStr[0]) LOGW("unknown rig '%s' for '%s'", rigNameStr, label ? label : "?"); return; }
    Anim3D::Animator* ma = API_getMeshAnimator(meshIdx);
    if (!ma) { LOGW("rig '%s' for '%s': mesh %d has no mesh animator (no skin / joints in the glTF?): T-pose", rigNameStr ? rigNameStr : "", label ? label : "?", meshIdx); return; }

    bool done = false;
    for (auto& pr : gApplied) if (pr.first == meshIdx && pr.second == rig) { done = true; break; }
    if (!done) {
        gApplied.push_back({ meshIdx, rig });
        const Rig& r = gRigs[rig];
        const char* meshFile = gMeshes[meshIdx].file;

        // Configure this rig's overlay layers on the mesh animator (once).
        for (size_t Li = 0; Li < r.layers.size(); Li++) {
            const LayerDef& ld = r.layers[Li];
            std::vector<const char*> maskPtrs; for (const std::string& m : ld.boneMask) maskPtrs.push_back(m.c_str());
            Anim3D::configureLayer(ma, (int)Li, ld.name.c_str(), maskPtrs.data(), (int)maskPtrs.size(), ld.additive);
        }
        int baseClips = ma->clipCount;      // clips that came with the mesh file itself
        for (const ClipDef& d : r.clips) {
            bool sameFile = d.file.empty() || d.file == meshFile;
            if (sameFile) {
                // Clip already inside the character's own file: find by glTF name and rename.
                int idx = -1;
                for (int c = 0; c < baseClips; c++)
                    if (d.source.empty() ? (c == 0) : !strcmp(ma->clips[c].name, d.source.c_str())) { idx = c; break; }
                if (idx < 0) { LOGW("rig '%s': clip '%s' (source '%s') not found in '%s'", r.name.c_str(), d.name.c_str(), d.source.c_str(), meshFile); continue; }
                strncpy(ma->clips[idx].name, d.name.c_str(), sizeof(ma->clips[idx].name) - 1);
                ma->clips[idx].loop = d.loop;
                if (d.speed > 0.f) ma->clips[idx].fps = 30.f * d.speed;
            } else if (Anim3D::findClip(ma, d.name.c_str()) < 0) {
                int added = API_loadGLTFAnimNamed(d.file.c_str(), meshIdx, d.source.c_str(), d.name.c_str(), d.speed, d.loop ? 1 : 0, d.transMode, d.useScale, d.rotMode);
                if (added <= 0) LOGW("rig '%s': could not load clip '%s' from '%s'", r.name.c_str(), d.name.c_str(), d.file.c_str());
            }
        }
        // Blending rules from animation.json for every clip of the rig
        for (const ClipDef& d : r.clips) {
            int ci = Anim3D::findClip(ma, d.name.c_str());
            if (ci < 0) continue;
            Anim3D::AnimClip& c = ma->clips[ci];
            c.layerIdx = -1; c.additive = false;
            if (!d.layer.empty()) {
                int Li = -1; for (size_t k = 0; k < r.layers.size(); k++) if (r.layers[k].name == d.layer) { Li = (int)k; break; }
                if (Li < 0) LOGW("rig '%s': clip '%s' references unknown layer '%s'", r.name.c_str(), d.name.c_str(), d.layer.c_str());
                else { c.layerIdx = Li; c.additive = d.additiveSet ? d.additiveVal : r.layers[Li].additive; }
            }
            c.noBlend   = !d.blending;
            c.blendTime = d.blendTime;
            c.withCount = 0;
            for (const std::string& w : d.withAnim) {
                if (c.withCount >= 8) break;
                strncpy(c.withAnim[c.withCount], w.c_str(), 31);
                c.withAnim[c.withCount][31] = '\0';
                c.withCount++;
            }
        }
        ma->rigId = rig;
        LOGW("rig '%s' applied to '%s' (mesh %d): %d clips (%d from its own file), %d bones", r.name.c_str(), meshFile, meshIdx, ma->clipCount, baseClips, ma->skeleton ? ma->skeleton->boneCount : 0);
    }
    syncNodeLayers(nodeAnimator, ma);
    syncNodeClips(nodeAnimator, ma);
    nodeAnimator->rigId = rig;
}

} // namespace AnimData
