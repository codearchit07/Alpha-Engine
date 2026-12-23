// =============================================================================
// Runtime/ParticleBindings.cpp  -  see ParticleBindings.h
// =============================================================================
#include "Runtime/ParticleBindings.h"
#include "Runtime/ScriptAPI.h"
#include "Runtime/ScriptBridge.h"
#include "world/ParticleSystem.h"
#include <set>
#include <string>
#define TAG "ParticleBindings"
#include "foundation/Log.h"

using TDWorld::Vector3;

namespace {

std::set<std::string>& failedPresets() { static std::set<std::string> s; return s; }   // warned about once, not on every shot

// the preset is loaded from assets/Particles/<name>.toml the first time it is needed
bool ensurePreset(const std::string& name) {
    if (TDWorld::ParticleSystem::hasPreset(name)) return true;
    if (failedPresets().count(name)) return false;
    const std::string path = "res://Particles/" + name + ".toml";
    std::string text, err;
    if (!ScriptBridge::ReadAssetText(path.c_str(), text)) {
        LOGW("Particles.Burst('%s'): %s not found", name.c_str(), path.c_str());
        failedPresets().insert(name);
        return false;
    }
    if (!TDWorld::ParticleSystem::definePreset(name, text, err)) {
        LOGW("Particles.Burst('%s'): %s: %s", name.c_str(), path.c_str(), err.c_str());
        failedPresets().insert(name);
        return false;
    }
    const TDWorld::ParticleEmitter* em = TDWorld::ParticleSystem::preset(name);      // one line in the log the first time a preset is used
    LOGW("Particles: preset '%s' loaded (texture '%s', %d-%d particles per burst)", name.c_str(), em ? em->material.texture.c_str() : "?", em ? em->countMin : 0, em ? em->countMax : 0);
    return true;
}

}  // namespace

namespace ParticleBindings {

void registerAll() {
    using ScriptAPI::Call;
    using ScriptAPI::Type;
    ScriptAPI::BindStatic("Particles", "Burst", Type::Void, {{Type::String, "preset"}, {Type::Vec3, "position"}, {Type::Vec3, "direction"}}, [](Call& c) {
        const std::string name = c.GetString(0);
        if (!ensurePreset(name)) return;
        const ScriptAPI::Vec3 p = c.GetVec3(1), d = c.GetVec3(2);
        TDWorld::ParticleSystem::burst(name, Vector3(p.x, p.y, p.z), Vector3(d.x, d.y, d.z));
    });
}

}  // namespace ParticleBindings
