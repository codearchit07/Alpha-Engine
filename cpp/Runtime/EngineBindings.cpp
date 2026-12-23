// =============================================================================
// Runtime/EngineBindings.cpp — Engine.* for GScript: the engine's debug / settings values, by name.
//
//   Engine.SetBool("shadow.enabled", false);      bool on = Engine.GetBool("hud.fps");
//   Engine.SetFloat("light.exposure", 1.1);       float v = Engine.GetFloat("audio.master");
//   Engine.Fps();   Engine.StatLine(i) / Engine.StatLineCount()   (the live stats lines of the debug panel)
//
// Every key is a row of the two tables below (name -> the EngineFacade getter / setter): the debug panel (ui/match.xml + DebugPanel.gs) and the
// settings page (ui/settings.xml + SettingsPage.gs) are XML + script and read / write the engine only through here. An unknown key logs a warning.
// =============================================================================
#include "ScriptAPI.h"
#include "ScriptBindings.h"
#include "Runtime/EngineFacade.h"
#include "foundation/RuntimeState.h"
#include "foundation/Log.h"
#include "render/RenderAPI.h"
#include "foundation/EngineSettings.h"
#include "render/PostFX.h"
#include "render/LightSystem.h"
#include "world/World.h"
#include "ui/AlphaUI.h"
#include <cstdio>
#include <cstring>
#include <string>
#include "foundation/Profiler.h"   // Engine.ProfilerLine / ProfilerEnable: the profiler box of the match HUD

#undef  TAG
#define TAG "EngineBindings"

extern float gFps;   // app/AndroidEntry.cpp: frames per second, smoothed

namespace {

using ScriptAPI::Type;
using ScriptAPI::Call;

struct FloatKey { const char* key; float (*get)(); void (*set)(float); };
struct BoolKey  { const char* key; bool  (*get)(); void (*set)(bool); };

namespace E = EngineFacade;

bool  getMidShadow()              { return gDbgMidShadow; }
void  setMidShadow(bool v)        { gDbgMidShadow = v; }
bool  getPbr()                    { return gSettings.graphics.pbrSpecular > 0.001f; }          // PBR specular + ambient reflection on / off (off = the lean diffuse path)
void  setPbr(bool v)              { gSettings.graphics.pbrSpecular = v ? 1.0f : 0.0f; }
bool  getSort()                   { return gSettings.render.sortOpaque; }
void  setSort(bool v)             { gSettings.render.sortOpaque = v; }
bool  getTexLod()                 { return gSettings.graphics.texLod; }
void  setTexLod(bool v)           { gSettings.graphics.texLod = v; }
bool  getPrepass()                { return gSettings.render.depthPrepass; }
void  setPrepass(bool v)          { gSettings.render.depthPrepass = v; }
bool  getPost()                   { return !PostFX::Bypassed(); }
void  setPost(bool v)             { PostFX::SetBypass(!v); }
bool  getDrawColliders()          { return gDebugDrawColliders; }
void  setDrawColliders(bool v)    { gDebugDrawColliders = v; }

// Rendering profile (engine_config.toml [ProfileLow/Balanced/High]): the slider value 0 / 1 / 2 selects low / balanced / high and applies it live.
const char* const kProfileNames[] = { "low", "balanced", "high" };
float getProfile()                { for (int i = 0; i < 3; i++) if (gSettings.profile == kProfileNames[i]) return (float)i; return 1.f; }
void  setProfile(float v)         { int i = (int)(v + 0.5f); if (i < 0) i = 0; if (i > 2) i = 2; EngineSettings_applyProfile(kProfileNames[i]); }
float getTargetFps()              { return gSettings.render.targetFps; }
void  setTargetFps(float v)       { gSettings.render.targetFps = v < 15.f ? 15.f : (v > 120.f ? 120.f : v); }
bool  getDynRes()                 { return gSettings.render.dynamicResolution; }
void  setDynRes(bool v)           { gSettings.render.dynamicResolution = v; }

const FloatKey kFloats[] = {
    {"render.profile",    getProfile,                 setProfile},
    {"render.targetFps",  getTargetFps,               setTargetFps},
    {"shadow.softness",   E::Shadow::Softness,        E::Shadow::SetSoftness},
    {"shadow.darkness",   E::Shadow::Darkness,        E::Shadow::SetDarkness},
    {"shadow.ambientFill",E::Shadow::AmbientFill,     E::Shadow::SetAmbientFill},
    {"shadow.bias",       E::Shadow::BiasMeters,      E::Shadow::SetBiasMeters},
    {"shadow.range",      E::Shadow::Range,           E::Shadow::SetRange},
    {"light.sun",         E::Lighting::SunIntensity,  E::Lighting::SetSunIntensity},
    {"light.ambient",     E::Lighting::Ambient,       E::Lighting::SetAmbient},
    {"light.fog",         E::Lighting::FogDensity,    E::Lighting::SetFogDensity},
    {"light.exposure",    E::Lighting::Exposure,      E::Lighting::SetExposure},
    {"light.gamma",       E::Lighting::Gamma,         E::Lighting::SetGamma},
    {"camera.eyeHeight",  E::Camera::EyeHeight,       E::Camera::SetEyeHeight},
    {"camera.distance",   E::Camera::Distance,        E::Camera::SetDistance},
    {"perf.lodFull",      E::Perf::AnimLodFullRange,  E::Perf::SetAnimLodFullRange},
    {"perf.lodHalf",      E::Perf::AnimLodHalfRange,  E::Perf::SetAnimLodHalfRange},
    {"perf.lodLow",       E::Perf::AnimLodLowRange,   E::Perf::SetAnimLodLowRange},
    {"perf.drawDistance", E::Perf::DrawDistance,      E::Perf::SetDrawDistance},
    {"perf.animSpeed",    E::Perf::AnimSpeed,         E::Perf::SetAnimSpeed},
    {"audio.master",      E::Audio::MasterVolume,     E::Audio::SetMasterVolume},
    {"audio.music",       E::Audio::MusicVolume,      E::Audio::SetMusicVolume},
    {"audio.sfx",         E::Audio::SfxVolume,        E::Audio::SetSfxVolume},
};

const BoolKey kBools[] = {
    {"render.dynres",     getDynRes,                  setDynRes},
    {"shadow.enabled",    E::Shadow::Enabled,         E::Shadow::SetEnabled},
    {"shadow.far",        E::Shadow::FarShadows,      E::Shadow::SetFarShadows},
    {"shadow.mid",        getMidShadow,               setMidShadow},
    {"render.pbr",        getPbr,                     setPbr},
    {"render.post",       getPost,                    setPost},
    {"render.sort",       getSort,                    setSort},
    {"render.prepass",    getPrepass,                 setPrepass},
    {"render.texlod",     getTexLod,                  setTexLod},
    {"shadow.preview",    E::Shadow::DebugPreview,    E::Shadow::SetDebugPreview},
    {"world.skybox",      E::World::SkyboxEnabled,    E::World::SetSkyboxEnabled},
    {"ui.scaleToScreen",  E::UISettings::ScaleToScreen, E::UISettings::SetScaleToScreen},
    {"perf.gpuSkinning",  E::Perf::GpuSkinning,       E::Perf::SetGpuSkinning},
    {"perf.bindPose",     E::Perf::BindPoseView,      E::Perf::SetBindPoseView},
    {"perf.animLod",      E::Perf::AnimLodEnabled,    E::Perf::SetAnimLodEnabled},
    {"perf.shadowCull",   E::Perf::ShadowCastersCulled, E::Perf::SetShadowCastersCulled},
    {"gameplay.hitboxes", E::Gameplay::ShowHitboxes,  E::Gameplay::SetShowHitboxes},
    {"gameplay.colliders",getDrawColliders,           setDrawColliders},   // engine_config.toml [Debug] draw-colliders, live
    {"hud.fps",           E::Hud::ShowFps,            E::Hud::SetShowFps},
    {"hud.profiler",      E::Hud::ShowProfiler,       E::Hud::SetShowProfiler},
    {"hud.hp",            E::Hud::ShowHp,             E::Hud::SetShowHp},
};

const FloatKey* findFloat(const std::string& k) { for (const auto& f : kFloats) if (k == f.key) return &f; LOGW("Engine: unknown float key '%s'", k.c_str()); return nullptr; }
const BoolKey*  findBool (const std::string& k) { for (const auto& b : kBools)  if (k == b.key) return &b; LOGW("Engine: unknown bool key '%s'",  k.c_str()); return nullptr; }

// The debug panel's live stats, one line each (the lines DebugPanel.gs shows).
constexpr int kStatLines = 7;
std::string statLine(int i) {
    char b[120];
    switch (i) {
    case 0: snprintf(b, sizeof(b), "FPS %.0f   frame %.1f ms", gFps, gFps > 0.f ? 1000.f / gFps : 0.f); break;
    case 1: snprintf(b, sizeof(b), "3D CPU %.2f ms   skin %.2f ms", gStat3dCpuMs, gStatSkinMs); break;
    case 2: snprintf(b, sizeof(b), "nodes %d   animated %d   CPU re-skins/frame %.1f", gStatNodes, gStatAnimated, gStatReskinned); break;
    case 3: { Camera* cam = TDWorld::getActiveCamera();
              if (cam) snprintf(b, sizeof(b), "cam yaw %.2f  pitch %.2f  fov %.2f", cam->yaw, cam->pitch, cam->fov);
              else     snprintf(b, sizeof(b), "cam --"); break; }
    case 4: snprintf(b, sizeof(b), "sun (%.2f, %.2f, %.2f)", gLightData.dirDir[0], gLightData.dirDir[1], gLightData.dirDir[2]); break;
    case 5: snprintf(b, sizeof(b), "skinning: %s%s", API_gpuSkinActive() ? "GPU" : "CPU", API_gpuSkinAvailable() ? "" : " (GPU unavailable)"); break;
    case 6: snprintf(b, sizeof(b), "UI: 1 AU = %.2f px   screen %.0f x %.0f AU   canvas %.0f x %.0f", UI::scale(), UI::width(), UI::height(), UI::referenceWidth(), UI::referenceHeight()); break;
    default: b[0] = 0;
    }
    return b;
}

} // namespace

namespace ScriptBindings {

void RegisterEngineAPI() {
    using ScriptAPI::BindStatic;
    const char* S = "Engine";
    BindStatic(S, "GetFloat", Type::Float, {{Type::String, "key"}}, [](Call& c) { const FloatKey* k = findFloat(c.GetString(0)); c.ReturnFloat(k ? k->get() : 0.f); });
    BindStatic(S, "SetFloat", Type::Void,  {{Type::String, "key"}, {Type::Float, "value"}}, [](Call& c) { if (const FloatKey* k = findFloat(c.GetString(0))) k->set(c.GetFloat(1)); });
    BindStatic(S, "GetBool",  Type::Bool,  {{Type::String, "key"}}, [](Call& c) { const BoolKey* k = findBool(c.GetString(0)); c.ReturnBool(k ? k->get() : false); });
    BindStatic(S, "SetBool",  Type::Void,  {{Type::String, "key"}, {Type::Bool, "value"}},  [](Call& c) { if (const BoolKey* k = findBool(c.GetString(0))) k->set(c.GetBool(1)); });
    BindStatic(S, "Fps",      Type::Float, {}, [](Call& c) { c.ReturnFloat(gFps); });
    BindStatic(S, "StatLineCount", Type::Int, {}, [](Call& c) { c.ReturnInt(kStatLines); });
    BindStatic(S, "StatLine", Type::String, {{Type::Int, "i"}}, [](Call& c) { c.ReturnString(statLine(c.GetInt(0))); });
    // The profiler box (foundation/Profiler.h): ProfilerEnable(true) switches the GPU timing on (it is off while the box is hidden),
    // ProfilerLine(i) is row i of the report, rebuilt twice a second.
    BindStatic(S, "ProfilerEnable", Type::Void, {{Type::Bool, "on"}}, [](Call& c) { Prof::setEnabled(c.GetBool(0)); });
    BindStatic(S, "ProfilerLineCount", Type::Int, {}, [](Call& c) { c.ReturnInt(Prof::lineCount()); });
    BindStatic(S, "ProfilerLine", Type::String, {{Type::Int, "i"}}, [](Call& c) { c.ReturnString(Prof::line(c.GetInt(0))); });
}

} // namespace ScriptBindings
