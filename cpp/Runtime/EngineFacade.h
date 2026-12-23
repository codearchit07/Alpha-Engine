#pragma once
// =============================================================================
// Runtime/EngineFacade.h  —  Engine Facade
// =============================================================================
// A single, narrow bridge between UI/debug code and the engine's internals.
//
// WHY THIS EXISTS
// Before this file, the Settings/Debug panel reached directly into
// ~30 different pieces of engine state spread across half a dozen headers:
// gSettings.shadow.*, gSettings.camera.*, gLightData.*,
// gDbgAnimLod0/1/2, Volume::Master(),
// API_setGpuSkinEnabled(), ScriptSystem::GetScript<PlayerScript>(...), etc.
// Any future screen that wanted the same values (a pause menu, a remote
// debug console, a replay of settings from a save file) would have had to
// learn every one of those internals itself, and any rename/refactor of
// engine internals meant hunting through the UI code for direct references.
//
// This header is the ONE place that translates "a setting the player/dev can
// see and change" into "the actual engine field/API that holds it". Callers
// (Runtime/EngineBindings.cpp, or anything else in the future) should only
// ever go through `EngineFacade::...` — never touch gSettings/gDbg*/gLightData/Volume/
// GunAPI/API_*/ScriptSystem directly for anything exposed here.
//
// STYLE
// Plain, stateless, header-only functions grouped in nested namespaces by
// category (mirrors the Debug panel's own section headers: SHADOWS,
// LIGHTING & FOG, CAMERA, ...). Each Get* has the exact `bool()` / `float()`
// signature the debug-row helpers (dbgAddSwitch/dbgAddSlider) already take,
// so most rows can pass e.g. `EngineFacade::Shadow::Enabled` directly instead of
// wrapping it in a throwaway lambda.
//
// This does NOT move where the data actually lives (that would mean
// rewriting every read-site across world/*.cpp/CameraScript.h/GunAPI/etc,
// a much larger and riskier change) — it moves who is allowed to reach in
// and touch it directly. The storage stays put; the *access path* narrows
// to this one file.
// =============================================================================

#include "foundation/EngineSettings.h"          // gSettings
#include "render/LightSystem.h"         // gLightData
#include "foundation/RuntimeState.h"   // gDbg*, gDebug*
#include "scripts/PlayerCommon.h"
#include "scripts/GameAPI.h"          // Volume::, Scene::, Cam::
#include "world/World.h"           // TDWorld::
#include "render/RenderAPI.h"              // API_gpuSkinEnabled / API_setGpuSkinEnabled / bind-pose view
#include "ui/AlphaUI.h"
#include "ui/UIUnit.h"        // class UI: UI::scaleToScreen / UI::ScaleToScreen (UI.h doesn't include it)

namespace EngineFacade {

// ── Shadows ──────────────────────────────────────────────────────────────────
namespace Shadow {
    inline bool  Enabled()             { return gSettings.render.shadowEnabled; }
    inline void  SetEnabled(bool v)    { gSettings.render.shadowEnabled = v; }
    inline bool  FarShadows()          { return gDbgFarShadow; }
    inline void  SetFarShadows(bool v) { gDbgFarShadow = v; }
    inline float Softness()            { return gSettings.shadow.pcfRadius; }
    inline void  SetSoftness(float v)  { gSettings.shadow.pcfRadius = v; }
    inline float Darkness()            { return gSettings.shadow.strength; }
    inline void  SetDarkness(float v)  { gSettings.shadow.strength = v; }
    inline float AmbientFill()         { return gSettings.shadow.ambientFill; }
    inline void  SetAmbientFill(float v){ gSettings.shadow.ambientFill = v; }
    inline float BiasMeters()          { return gSettings.shadow.biasMeters; }
    inline void  SetBiasMeters(float v){ gSettings.shadow.biasMeters = v; }
    inline float Range()               { return gSettings.shadow.radius; }
    inline void  SetRange(float v)     { gSettings.shadow.radius = v; }
    inline bool  DebugPreview()        { return gSettings.debug.shadowDebug; }
    inline void  SetDebugPreview(bool v){ gSettings.debug.shadowDebug = v; }
}

// ── Lighting / fog ───────────────────────────────────────────────────────────
namespace Lighting {
    inline float SunIntensity()            { return gLightData.dirIntensity; }
    inline void  SetSunIntensity(float v)  { gLightData.dirIntensity = v; }
    inline float Ambient()                 { return gLightData.ambientIntensity; }
    inline void  SetAmbient(float v)       { gLightData.ambientIntensity = v; }
    inline float FogDensity()              { return gLightData.fogDensity; }
    inline void  SetFogDensity(float v) {
        gLightData.fogDensity        = v;
        gSettings.graphics.fogDensity     = v;
        gSettings.graphics.hasFogDensity  = true;
    }
    inline float Exposure()                { return gLightData.exposure; }
    inline void  SetExposure(float v) {
        gLightData.exposure      = v;
        gSettings.graphics.exposure   = v;
        gSettings.graphics.hasExposure = true;
    }
    inline float Gamma()                   { return gLightData.gamma; }
    inline void  SetGamma(float v) {
        gLightData.gamma      = v;
        gSettings.graphics.gamma   = v;
        gSettings.graphics.hasGamma = true;
    }
}

// ── World ────────────────────────────────────────────────────────────────────
namespace World {
    inline bool SkyboxEnabled()          { return gSettings.render.skyboxEnabled; }
    inline void SetSkyboxEnabled(bool v) { gSettings.render.skyboxEnabled = v; }
}

// ── Camera ───────────────────────────────────────────────────────────────────
namespace Camera {
    inline float EyeHeight()               { return gSettings.camera.eyeHeight; }
    inline void  SetEyeHeight(float v)     { gSettings.camera.eyeHeight = v; }
    // Read live by CameraScript every tick (see its _tickADS comment) — this
    // takes effect immediately, no rebuild/respawn needed.
    inline float Distance()                { return gSettings.camera.distance; }
    inline void  SetDistance(float v)      { gSettings.camera.distance = v; }
}

// ── UI / Alpha Unit ──────────────────────────────────────────────────────────
namespace UISettings {
    inline bool ScaleToScreen()          { return UI::scaleToScreen(); }
    inline void SetScaleToScreen(bool v) { UI::ScaleToScreen(v); }   // rebuilds the UI at the new scale next frame
}

// ── Performance / animation ───────────────────────────────────────────────────
namespace Perf {
    inline bool  GpuSkinning()             { return API_gpuSkinEnabled(); }
    inline void  SetGpuSkinning(bool v)    { API_setGpuSkinEnabled(v); }
    inline bool  BindPoseView()            { return API_bindPoseView(); }
    inline void  SetBindPoseView(bool v)   { API_setBindPoseView(v); }
    inline bool  AnimLodEnabled()          { return gDbgSkinLod; }
    inline void  SetAnimLodEnabled(bool v) { gDbgSkinLod = v; }

    // The three LOD range thresholds must stay ordered (full-rate <=
    // half-rate <= low-rate) or animation would visibly jump between rates
    // out of order as distance increases. Previously the caller (the old native debug panel's
    // slider callback) had to know and enforce that; now it's an invariant
    // the facade itself keeps — any caller can set Lod0 to a huge number
    // and get correct, consistent Lod1/Lod2 pushed up with it, rather than
    // relying on every call site to reimplement the same three-line clamp.
    inline float AnimLodFullRange()  { return gDbgAnimLod0; }
    inline void  SetAnimLodFullRange(float v) {
        gDbgAnimLod0 = v;
        if (gDbgAnimLod1 < v) gDbgAnimLod1 = v;
        if (gDbgAnimLod2 < gDbgAnimLod1) gDbgAnimLod2 = gDbgAnimLod1;
    }
    inline float AnimLodHalfRange()  { return gDbgAnimLod1; }
    inline void  SetAnimLodHalfRange(float v) {
        gDbgAnimLod1 = v;
        if (gDbgAnimLod2 < v) gDbgAnimLod2 = v;
    }
    inline float AnimLodLowRange()   { return gDbgAnimLod2; }
    inline void  SetAnimLodLowRange(float v) { gDbgAnimLod2 = v; }

    inline float DrawDistance()            { return gDbgDrawDist; }
    inline void  SetDrawDistance(float v)  { gDbgDrawDist = v; }
    inline bool  ShadowCastersCulled()     { return gDbgShadowCull; }
    inline void  SetShadowCastersCulled(bool v){ gDbgShadowCull = v; }
    inline float AnimSpeed()               { return gDbgAnimScale; }
    inline void  SetAnimSpeed(float v)     { gDbgAnimScale = v; }
}

// ── Audio ────────────────────────────────────────────────────────────────────
namespace Audio {
    inline float MasterVolume()            { return Volume::GetMaster(); }
    inline void  SetMasterVolume(float v)  { Volume::Master(v); }
    inline float MusicVolume()             { return Volume::GetMusic(); }
    inline void  SetMusicVolume(float v)   { Volume::Music(v); }
    inline float SfxVolume()               { return Volume::GetSFX(); }
    inline void  SetSfxVolume(float v)     { Volume::SFX(v); }
}

// ── Gameplay ─────────────────────────────────────────────────────────────────
namespace Gameplay {
    inline bool ShowHitboxes()        { return gDebugShowHitboxes; }
    inline void SetShowHitboxes(bool v){ gDebugShowHitboxes = v; }
}

// ── HUD ──────────────────────────────────────────────────────────────────────
namespace Hud {
    inline bool ShowFps()          { return gSettings.debug.showFps; }
    inline void SetShowFps(bool v) { gSettings.debug.showFps = v; }
    inline bool ShowProfiler()          { return gSettings.debug.showProfiler; }
    inline void SetShowProfiler(bool v) { gSettings.debug.showProfiler = v; }
    inline bool ShowHp()           { return gSettings.debug.showHp; }
    inline void SetShowHp(bool v)  { gSettings.debug.showHp = v; }
}

} // namespace EngineFacade
