#pragma once
// =============================================================================
// engine/LightSystem.h  — Lighting data loaded from world.lgt JSON
// =============================================================================
// world.lgt is a simple JSON file that controls all scene lighting and
// post-processing.  Load it from a scene node:
//
//   node {
//       name: SceneLights
//       light { linkFrom: world.lgt }
//   }
//
// The scene parser calls LightSystem_load(path, mgr) when it sees that node.
// LightSystem_apply() is called every frame from API_beginDraw() and uploads
// all uniforms to the currently bound scene shader.
//
// Uniforms driven by LightSystem:
//   vec3  uSunDir            — directional light direction (world space)
//   vec3  uSunColor          — directional light RGB colour
//   vec3  uAmbient           — ambient RGB (pre-multiplied by intensity)
//   float uExposure          — HDR exposure multiplier
//   float uGamma             — gamma (applied after Reinhard tone-map)
//   vec3  uFogColor          — fog RGB
//   float uFogDensity        — exponential fog density coefficient
//   vec3  uPt0Pos/Color      — point light 0 world-space position + RGB
//   float uPt0Intensity/Radius
//   vec3  uPt1Pos/Color      — point light 1
//   float uPt1Intensity/Radius
// =============================================================================

#include <android/asset_manager.h>

// ── Point light ───────────────────────────────────────────────────────────────
struct PointLight {
    float pos[3]   = {0,0,0};
    float color[3] = {1,1,1};
    float intensity = 0.0f;   // 0 = disabled
    float radius    = 10.0f;
};

// ── Full light data (defaults = reasonable outdoor scene) ─────────────────────
struct LightData {
    // Ambient
    float ambientColor[3]    = {0.45f, 0.48f, 0.58f};  // bright blue-sky ambient
    float ambientIntensity   = 0.85f;

    // Directional (sun) — afternoon angle, warm light
    float dirDir[3]          = {0.6f, 0.55f, 0.3f};
    float dirColor[3]        = {1.0f, 0.95f, 0.80f};
    float dirIntensity       = 1.15f;

    // Point lights (up to 2)
    PointLight pt[2];

    // HDR post-processing
    float exposure           = 1.0f;
    float gamma              = 2.2f;

    // Exponential fog
    float fogColor[3]        = {0.70f, 0.75f, 0.85f};
    float fogDensity         = 0.008f;

    bool loaded              = false;
};

extern LightData gLightData;

// Load from world.lgt JSON (APK asset).  Returns false on parse error.
// Safe to call multiple times — last call wins.
bool LightSystem_load(const char* lgtFile, AAssetManager* mgr);

// Upload all lighting uniforms to the currently bound GL program.
// Call inside API_beginDraw() after glUseProgram(API_gProg).
// The function looks up uniform locations by name on first call and caches them.
void LightSystem_apply();

// Reset to defaults (e.g. before loading a new scene)
void LightSystem_reset();
