#pragma once

// Default gravity used as fallback when gSettings is not yet loaded.
// NOTE: These are only used as pre-load fallbacks. Once gSettings.loaded is true,
//       all subsystems must read from gSettings directly — never from these constants.
#include "foundation/PhysicsDefaults.h"   // kDefaultGravity
static constexpr float kDefaultFOV         =  0.80f;
static constexpr float kDefaultSensitivity =  0.005f;
static constexpr float kDefaultCamDistance =  1.3f;   // default camera distance
static constexpr float kDefaultCamOffset   =  0.2f;   // default camera right offset

// =============================================================================
// foundation/EngineSettings.h - the ENGINE's own settings (render, shadows, post-process, UI scale, debug switches)
// =============================================================================
// Not a game config: nothing about the game (characters, weapons, cameras, tunables) lives here - that is data (Characters/*.toml, Weapons/*.toml,
// Cameras/*.toml), XML attributes (<Character3D alpha:stepUp>, <Camera3D alpha:distance> ...) and G# scripts. These are the knobs of the renderer,
// read once at boot from assets/engine_config.toml ([Render] [Shadow] [Graphics] [Ui] [Debug]) and changed live through Engine.SetFloat / SetBool.
//   EngineSettings_load("res://engine_config.toml");     every subsystem then reads gSettings
// =============================================================================

#include <android/asset_manager.h>
#include <stdbool.h>
#include <string>
#include <map>

struct EngineSettings {

    // ── Shadow ────────────────────────────────────────────────────────────────
    struct {
        bool  enabled    = true;
        int   resolution = 2048;
        float strength   = 0.88f;
        float bias       = 0.003f;   // LEGACY (normalised depth units) — no longer used, see biasMeters
        // Depth bias in WORLD units (metres). The old normalised `bias` was
        // multiplied by the light's depth range (radius*5), so 0.003 with the
        // default radius meant ~0.42 m — anything closer than that to the
        // surface behind it cast NO shadow, which is why shadows started a
        // visible gap away from the character's feet / the wall base
        // ("peter-panning"). The shadow pass renders BACK faces, so acne is
        // already avoided and only a few cm of bias are needed.
        float biasMeters = 0.05f;
        // Fraction of the ambient light kept INSIDE shadows (0..1). The shader
        // used to hard-code 0.25, so shadows received a quarter of the ambient
        // light and looked almost black. Higher = lighter, softer-looking shadows.
        float ambientFill = 0.60f;
        float radius     = 28.0f;   // NEAR cascade half-extent (m), follows the player, sharp
        float pcfRadius  = 1.0f;
        int   updateEvery = 1;      // re-render the shadow map every Nth frame (1 = every frame, in step with the scene; larger = cheaper but moving shadows lag)
        // FAR cascade: a second, coarser shadow map that also follows the
        // player but covers a much bigger area, so sun shadows exist
        // everywhere instead of only within `radius` of the player. The near
        // cascade still wins wherever it covers (crisp shadows close up).
        // MID cascade: sits between the near and the far map (near = crisp, mid = medium, far = coarse): the three together are the
        // cascaded shadow map. Same centre (the player); each level covers a wider area with the same number of texels.
        float midRadius     = 70.0f;   // half-extent (m); <= 0 disables the mid cascade
        int   midResolution = 1024;    // texels per side
        float midBias       = 0.15f;   // depth bias in WORLD units
        float farRadius     = 160.0f;  // half-extent (m); <= 0 disables the far cascade
        int   farResolution = 1024;    // texels per side (memory: ~8 MB at 1024)
        float farBias       = 0.30f;   // depth bias in WORLD units (the far map's texels are big)
    } shadow;

    // ── Physics ───────────────────────────────────────────────────────────────
    struct { float skinWidth = 0.03f; float stepUp = 0.5f; int collisionSteps = 4; } physics;   // collisionSteps: [Physics] - the most steps ONE collision resolution may take (sweep bounces and depenetration passes each)   // m: gap the character capsule keeps from surfaces (<Character3D alpha:skinWidth> overrides it)

    // ── Render flags ──────────────────────────────────────────────────────────
    struct {
        bool shadowEnabled = true;
        bool skyboxEnabled = true;
        bool fxaaEnabled   = false;
        int  msaa          = 0;
        bool  lodEnabled   = true;    // static-batch LOD: far chunks use a vertex-clustered copy
        float lodDistance  = 35.f;    // m from the camera beyond which the LOD copy is drawn
        float lodCell      = 0.35f;   // clustering cell size (m): bigger = fewer triangles in the LOD copy
        float drawDistance = 0.f;     // m: static chunks beyond this are not drawn (0 = unlimited)
        bool  depthPrepass = true;    // a depth-only pass over the visible static chunks before they are shaded: no hidden surface runs the scene shader (house interiors)
        bool  sortOpaque   = true;    // draw the visible static chunks nearest-first (early depth test kills what is behind them)
        float cullMinAngle = 0.002f;  // rad: a static chunk whose bounding sphere subtends less than this (about 2 px of radius) is not drawn (0 = off)
        float resolutionScale = 0.75f;   // 3D scene resolution as a fraction of the screen (0.5..1); the HUD stays full-res
        bool compressedTextures = true;   // opaque model textures are uploaded as ETC2 RGB8 (1/8 of the memory traffic; encoded once, then cached on disk). Needs OpenGL ES 3.0
        bool  animLod      = false;   // distance-based animation update rate (false = every animated node is updated every frame)
        float animLodFull  = 20.f;    // m: inside this range every frame (only when animLod = true)
        float animLodHalf  = 50.f;    // m: every 2nd frame up to here
        float animLodLow   = 100.f;   // m: every 6th frame up to here; beyond it the pose is frozen
        int  maxTextureSize = 1024;   // largest texture edge kept for model textures (larger ones are halved at load)
        // dynamic resolution: the 3D scene resolution follows the GPU load so the frame rate holds the target (the HUD stays full-res)
        bool  dynamicResolution = false;
        float targetFps         = 30.f;
        float minResolutionScale = 0.5f;
        float maxResolutionScale = 1.0f;
        // frames the CPU may run ahead of the GPU (a fence per frame). 1 = lowest input lag when the GPU is the bottleneck (vsync off); 0 = unlimited
        int   maxFramesInFlight = 2;
        bool  shaderVariants    = true;   // the scene shader is also built as lean variants (static opaque chunks, vegetation): see render/SceneVariants.h
        float shadowFilterTaps  = 1.0f;   // 1 = the shader's full PCF; 0 = a single bilinear tap everywhere (cheapest)
    } render;

    // ── Vegetation (instanced, separate from the static chunks) ───────────────
    // A node whose model has an alpha-tested material (leaves, grass), stands upright (yaw only) and has a uniform scale is not baked into
    // the static chunks: it is drawn instanced, with per-instance culling, distance density and a simplified far model.
    struct {
        bool  enabled      = true;
        bool  instancing   = true;    // false: vegetation is baked into the static chunks like any other prop (no GPU instancing)
        float lodDistance  = 30.f;    // m: beyond this an instance draws its simplified model
        float fullDistance = 35.f;    // m: every instance is drawn inside this range; beyond it the density falls (smoothly) to minDensity
        float smallDistance = 60.f;   // m: draw limit of small plants (grass, flowers, pebbles: bound radius < 1.2 m)
        float midDistance   = 100.f;  // m: draw limit of bushes and plants (bound radius < 3 m)
        float treeDistance  = 220.f;  // m: draw limit of trees and anything bigger
        float minDensity   = 0.25f;   // share of instances kept at the draw limit
        bool  shadows      = true;    // tall vegetation (trees) casts shadows from a very coarse model (shadow-only chunks); small plants never do
        float shadowMinHeight = 2.5f; // m: shorter models cast no shadow
        float shadowMaxCascade = 120.f;   // m: cascades wider than this do not draw the vegetation shadows
    } foliage;

    // ── Rendering profile: a named bundle of the settings above (engine_config.toml [ProfileLow] / [ProfileBalanced] / [ProfileHigh]) ───────────
    std::string profile = "balanced";
    std::map<std::string, std::map<std::string, double>> profiles;   // profile -> (key -> value) for the keys its table lists

    // (Player / weapon / enemy tuning is NOT here: it is DataObject toml (Characters/, Weapons/, Cameras/), read by G# scripts.)

    // ── Camera ────────────────────────────────────────────────────────────────
    struct {
        float fovDefault     = 0.80f;   // 
        float distance       = 1.3f;    // 
        float distanceADS    = 0.05f;   // 
        float rightOffset    = 0.2f;    // 
        float rightOffsetADS = 0.4f;    // 
        float sensitivity    = 0.005f;  // 
        float sensitivityADS = 0.001f;  // 
        float eyeHeight      = 3.0f;    // 
        // Spring arm: the third-person camera is pulled in when something solid
        // is between the player and where the camera wants to be, instead of
        // passing through walls / props / the ground.
        float adsForwardPush = 0.3f;    // 
        float adsSpeed       = 0.35f;   // 
        // Vertical look clamp, in radians. Was hardcoded as ±1.30f in three
        // separate places in world/*.cpp (setCameraPitch, the free-look
        // clamp, and applyAimAssist) — centralized here so it's one tunable
        // value instead of three constants that could drift out of sync.
        float maxPitch       = 1.30f;
        float minPitch       = -1.30f;
    } camera;

    // ── Graphics / post-process ───────────────────────────────────────────────
    struct {
        float exposure   = 0.92f;
        float gamma      = 2.20f;
        float fogDensity = 0.005f;
        float fogColor[3]= {0.55f, 0.62f, 0.78f};
        // True only for keys actually present in engine_config.toml's [Graphics] section.
        // world.lgt also defines exposure/gamma/fog; a key present here
        // OVERRIDES the .lgt value (see EngineSettings_apply), an absent one
        // leaves the .lgt value alone.
        // Optional light-level overrides (also live-tunable from the Debug panel).
        float ambientIntensity = 0.85f;
        float sunIntensity     = 1.15f;
        bool  hasAmbient = false, hasSun = false;
        bool  hasExposure = false, hasGamma = false, hasFogDensity = false, hasFogColor = false;

        // ── Realism controls (all optional in engine_config.toml "graphics") ───────────
        // Per-pixel lighting model used by assets/shaders/scene.frag. Every value
        // here is uploaded each frame by LightSystem_apply(), so they can also be
        // changed live from a script: Config values are read once at load, but
        // gSettings.graphics.* itself may be edited at runtime.
        float hemiStrength   = 0.0f;   // 0..1  sky/ground ambient split (0 = flat ambient, old look)
        float groundTint[3]  = {0.55f, 0.50f, 0.42f};  // colour of ambient bounced up from the ground
        // Distance-based texture quality (scene.frag uTexLod): beyond texLodStart metres the sampled mip level rises linearly, reaching +texLodBias levels
        // texLodRange metres further (each level = a quarter of the texels read). texLod = false or texLodBias = 0 turns it off.
        bool  texLod         = true;
        float texLodStart    = 3.0f;
        float texLodRange    = 22.0f;
        float texLodBias     = 4.0f;
        float wrap           = 0.0f;   // 0..1  half-Lambert wrap: softens the sun terminator on skin/foliage
        float specPower      = 48.f;    // Blinn-Phong exponent (higher = tighter highlight)
        float specStrength   = 0.0f;   // 0 disables specular
        float fresnel        = 0.0f;   // 0..1  sky reflection at grazing angles (rim sheen)
        // PBR surface defaults for every textured mesh (scene.frag): a material with no maps uses these
        float pbrRoughness   = 0.70f;  // 0.2 (glossy) .. 1 (matte)
        float pbrMetallic    = 0.0f;   // 0 dielectric .. 1 metal
        float pbrSpecular    = 1.0f;   // scale of the specular reflection (0 = diffuse only)
        float saturation     = 1.0f;   // colour grading, 1 = neutral
        float contrast       = 1.0f;   // colour grading, 1 = neutral
        float colorGrade[3]  = {1.02f, 1.00f, 0.96f};  // per-channel multiplier (warm/cool tint)
        float fogHeightFalloff = 0.0f; // 0 = uniform fog; >0 = fog thins out with altitude
        float fogSunScatter  = 0.0f;   // 0..1  fog glows toward the sun (aerial perspective)
        float groundDetail   = 0.0f;   // 0..1  procedural colour variation on flat-colour ground
        float groundDetailScale = 0.45f;// noise frequency (1/m)
        float dither         = 0.0f;    // 1 = break up 8-bit banding in gradients, 0 = off
        // Sky dome (sky.frag)
        float skySunSize     = 1.0f;    // cos(angle) of the sun disc edge (0.9995 ~ 1.8 deg); 1.0 = no disc (use if your skybox photo already has a sun)
        float skySunGlow     = 0.0f;    // intensity of the procedural halo around the sun (0 = off)
        float skyHaze        = 0.45f;   // 0..1  horizon blends into fogColor so distant fog meets the sky
        // Optional overrides of world.lgt (only applied when the key is present)
        float sunDirection[3] = {0.6f, 0.55f, 0.3f};
        float sunColor[3]     = {1.0f, 0.95f, 0.80f};
        float ambientColor[3] = {0.45f, 0.48f, 0.58f};
        bool  hasSunDirection = false, hasSunColor = false, hasAmbientColor = false;
    } graphics;

    // ── UI / Alpha Unit (see core/Dp.h) ───────────────────────────────────────
    // The UI is laid out on a reference canvas measured in AU and scaled to the
    // screen. engine_config.toml: "ui": { "referenceWidth": 1020, "referenceHeight": 700,
    //                          "scaleToScreen": true, "scaleMode": "fit" }
    struct {
        float refW          = 1020.f;
        float refH          = 700.f;
        bool  scaleToScreen = true;
        int   scaleMode     = 0;      // 0 fit (default), 1 width, 2 height
    } ui;

    // ── Debug ─────────────────────────────────────────────────────────────────
    struct {
        bool showFps     = true;
        bool showProfiler = false;   // the profiler box of the match HUD (Settings > Show Profiler); off until the player turns it on
        bool showHp      = true;
        bool shadowDebug = false;
    } debug;

    bool loaded = false;
};

extern EngineSettings gSettings;

// Applies a named rendering profile (low / balanced / high) over the loaded settings; false = no such profile.
bool EngineSettings_applyProfile(const char* name);
bool EngineSettings_load(const char* resPath);   // engine_config.toml -> gSettings (false: file missing / unreadable; the defaults stay)
void EngineSettings_beginScene();                // a scene was unloaded: graphics / shadow / post-effect values go back to what engine_config.toml said
bool EngineSettings_applyEnvironment(const char* resPath);   // a scene's <Environment alpha:config="...">: its toml overrides the look (world.lgt + engine_config.toml)
void EngineSettings_apply();                     // gSettings.graphics -> gLightData (again after every LightSystem_load)
