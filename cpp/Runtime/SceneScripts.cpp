#include "Runtime/SceneScripts.h"
#include "world/World.h"
#include "world/SceneHooks.h"
#include "Runtime/ScriptSystem.h"
#include "Runtime/ScriptComponent.h"
#include "Runtime/ScriptBindings.h"
#include "foundation/MiniJson.h"
#include "foundation/Log.h"
#include <map>
#include <stdlib.h>
#include <string.h>
#include <vector>

#undef TAG
#define TAG "SceneScripts"

namespace {

// <Param alpha:value="..."> -> JSON value: true/false, a number, "a,b,c" (all numbers) = an array, anything else a string.
bool asNumber(const std::string& t, double& out) {
    if (t.empty()) return false;
    char* end = nullptr; out = strtod(t.c_str(), &end);
    while (end && *end == ' ') end++;
    return end && *end == 0;
}
mj::Value paramValue(const std::string& raw) {
    mj::Value v; double d;
    if (raw == "true" || raw == "false") { v.t = mj::Type::Bool; v.b = (raw == "true"); return v; }
    if (asNumber(raw, d)) { v.t = mj::Type::Num; v.n = d; return v; }
    if (raw.find(',') != std::string::npos) {
        mj::Value arr; arr.t = mj::Type::Arr; bool allNum = true; size_t i = 0;
        while (i <= raw.size()) {
            size_t j = raw.find(',', i); if (j == std::string::npos) j = raw.size();
            std::string part = raw.substr(i, j - i); while (!part.empty() && part.front() == ' ') part.erase(part.begin());
            mj::Value e; if (asNumber(part, d)) { e.t = mj::Type::Num; e.n = d; arr.a.push_back(e); } else { allNum = false; break; }
            i = j + 1;
        }
        if (allNum) return arr;
    }
    v.t = mj::Type::Str; v.s = raw; return v;
}

} // namespace

namespace SceneScripts {

int attachPending() {
    std::vector<TDWorld::SceneScriptRef> refs;
    TDWorld::drainSceneScripts(refs);
    // [Export] overrides first: one object per node, set BEFORE the node's scripts are added (they are read in the constructors)
    std::map<int, mj::Value> params;
    for (const TDWorld::SceneScriptRef& r : refs) {
        if (r.params.empty()) continue;
        mj::Value& o = params[r.nodeId]; o.t = mj::Type::Obj;
        for (const auto& kv : r.params) { o.keys.push_back(kv.first); o.vals.push_back(paramValue(kv.second)); }
    }
    for (const auto& kv : params) ScriptBindings::SetNodeParams(kv.first, kv.second);

    int attached = 0;
    for (const TDWorld::SceneScriptRef& r : refs) {
        Node3D* node = TDWorld::findNodeById(r.nodeId);
        if (!node) { LOGW("scene script '%s': node #%d is gone", r.script.c_str(), r.nodeId); continue; }
        if (HasScriptComponent(node, r.script)) continue;           // a scene never attaches one script twice to the same node
        if (AddScriptComponent(node, r.script)) attached++;           // one ScriptComponent per <Script> element
        else LOGW("scene script '%s' on '%s' did not start (is it in assets/scripts and in game.gsrc?)", r.script.c_str(), node->name);
    }
    return attached;
}

bool hasPending() { return TDWorld::hasPendingSceneScripts(); }

} // namespace SceneScripts
