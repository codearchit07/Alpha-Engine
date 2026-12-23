// =============================================================================
// engine/EngineSettings.cpp - assets/engine_config.toml -> gSettings
//   [Render] [Shadow] [Graphics] [Ui] [Debug]   (the engine's own knobs; [Main] names the first scene and is read by the boot code)
// Every key is optional: what the file does not say keeps the default compiled into EngineSettings (foundation/EngineSettings.h).
// =============================================================================
#include "foundation/EngineSettings.h"
#include "foundation/MiniToml.h"
#include "foundation/RuntimeState.h"
#include "render/LightSystem.h"
#include "render/PostFX.h"
#include "MemoryManager.h"
#include "io/FileSystem.h"
#include <android/log.h>
#include <string.h>
#include <stdlib.h>

#define TAG "EngineSettings"
#include "foundation/Log.h"

EngineSettings gSettings;

namespace {
float F(const mj::Value* t, const char* k, float d) { return (float)mj::getNum(t, k, d); }
int   I(const mj::Value* t, const char* k, int d)   { return mj::getInt(t, k, d); }
bool  B(const mj::Value* t, const char* k, bool d)  { return mj::getBool(t, k, d); }
bool  Has(const mj::Value* t, const char* k)        { return t && t->get(k) != nullptr; }
bool  Vec3(const mj::Value* t, const char* k, float out[3]) { return mj::getNumArray(t, k, out, 3) == 3; }
}

namespace {
// One table of graphics keys -> gSettings.graphics / PostFX. Used for engine_config.toml [Graphics] and for every section of an
// Environment.toml. A key that is absent keeps the current value; the "has" flags only ever turn ON (a present key overrides world.lgt).
void applyGraphicsTable(const mj::Value* g) {
    if (!g) return;
        auto& G = gSettings.graphics;
        G.exposure   = F(g, "exposure",   G.exposure);    if (Has(g, "exposure"))   G.hasExposure = true;
        G.gamma      = F(g, "gamma",      G.gamma);       if (Has(g, "gamma"))      G.hasGamma = true;
        G.fogDensity = F(g, "fogDensity", G.fogDensity);  if (Has(g, "fogDensity")) G.hasFogDensity = true;
        G.ambientIntensity = F(g, "ambientIntensity", G.ambientIntensity);  if (Has(g, "ambientIntensity")) G.hasAmbient = true;
        G.sunIntensity     = F(g, "sunIntensity",     G.sunIntensity);      if (Has(g, "sunIntensity")) G.hasSun = true;
        if (Vec3(g, "fogColor", G.fogColor)) G.hasFogColor = true;
        G.hemiStrength     = F(g, "hemiStrength",     G.hemiStrength);
        G.wrap             = F(g, "wrap",             G.wrap);
        G.texLod           = B(g, "texLod",           G.texLod);
        G.texLodStart      = F(g, "texLodStart",      G.texLodStart);
        G.texLodRange      = F(g, "texLodRange",      G.texLodRange);
        G.texLodBias       = F(g, "texLodBias",       G.texLodBias);
        G.specPower        = F(g, "specPower",        G.specPower);
        G.specStrength     = F(g, "specStrength",     G.specStrength);
        G.fresnel          = F(g, "fresnel",          G.fresnel);
        G.pbrRoughness     = F(g, "pbrRoughness",     G.pbrRoughness);
        G.pbrMetallic      = F(g, "pbrMetallic",      G.pbrMetallic);
        G.pbrSpecular      = F(g, "pbrSpecular",      G.pbrSpecular);
        G.saturation       = F(g, "saturation",       G.saturation);
        G.contrast         = F(g, "contrast",         G.contrast);
        G.fogHeightFalloff = F(g, "fogHeightFalloff", G.fogHeightFalloff);
        G.fogSunScatter    = F(g, "fogSunScatter",    G.fogSunScatter);
        G.groundDetail     = F(g, "groundDetail",     G.groundDetail);
        G.groundDetailScale= F(g, "groundDetailScale",G.groundDetailScale);
        G.dither           = F(g, "dither",           G.dither);
        G.skySunSize       = F(g, "skySunSize",       G.skySunSize);
        G.skySunGlow       = F(g, "skySunGlow",       G.skySunGlow);
        G.skyHaze          = F(g, "skyHaze",          G.skyHaze);
        Vec3(g, "groundTint", G.groundTint);
        Vec3(g, "colorGrade", G.colorGrade);
        if (Vec3(g, "sunDirection", G.sunDirection)) G.hasSunDirection = true;
        if (Vec3(g, "sunColor", G.sunColor)) G.hasSunColor = true;
        if (Vec3(g, "ambientColor", G.ambientColor)) G.hasAmbientColor = true;
        // Post effects (engine/PostFX.cpp). All optional; bloom = 0 turns the whole bloom pass off.
        PostFX::Settings& P = PostFX::Get();
        P.bloom          = F(g, "bloom",          P.bloom ? 1.f : 0.f) > 0.5f;
        P.bloomIntensity = F(g, "bloomIntensity", P.bloomIntensity);
        P.bloomThreshold = F(g, "bloomThreshold", P.bloomThreshold);
        P.bloomSoftKnee  = F(g, "bloomSoftKnee",  P.bloomSoftKnee);
        P.bloomRadius    = F(g, "bloomRadius",    P.bloomRadius);
        P.vignette       = F(g, "vignette",       P.vignette);
        P.chromatic      = F(g, "chromatic",      P.chromatic);
        P.grain          = F(g, "grain",          P.grain);
        P.sharpen        = F(g, "sharpen",        P.sharpen);
}

// the look engine_config.toml gave (captured after the load): a scene's <Environment> is laid over it, and unloading the scene restores it
decltype(EngineSettings::graphics) gBaseGraphics;
decltype(EngineSettings::shadow)   gBaseShadow;
PostFX::Settings                   gBasePost;
bool                               gHaveBase = false;
}  // namespace

// Applies the named profile over the current settings (live: the renderer reads these every frame; texture size, LOD cell and shadow-map
// RESOLUTIONS are baked at load, so those keys only take effect at the next start). Unknown name or a profile without a table: nothing changes.
bool EngineSettings_applyProfile(const char* name) {
    if (!name) return false;
    auto it = gSettings.profiles.find(name);
    if (it == gSettings.profiles.end()) return false;
    EngineSettings& c = gSettings;
    for (const auto& kv : it->second) {
        const std::string& k = kv.first; const double v = kv.second; const float f = (float)v; const bool b = v > 0.5;
        if      (k == "resolutionScale")      { c.render.resolutionScale = f; PostFX::Get().resolutionScale = f; }
        else if (k == "maxTextureSize")       c.render.maxTextureSize = (int)v;
        else if (k == "shadowEnabled")        { c.render.shadowEnabled = b; c.shadow.enabled = b; }
        else if (k == "shadowRadius")         c.shadow.radius = f;
        else if (k == "shadowMidRadius")      c.shadow.midRadius = f;
        else if (k == "shadowFarRadius")      c.shadow.farRadius = f;
        else if (k == "shadowUpdateEvery")    c.shadow.updateEvery = (int)v;
        else if (k == "shadowPcfRadius")      c.shadow.pcfRadius = f;
        else if (k == "shadowFilterTaps")     c.render.shadowFilterTaps = f;
        else if (k == "lodDistance")          c.render.lodDistance = f;
        else if (k == "lodCell")              c.render.lodCell = f;
        else if (k == "drawDistance")         c.render.drawDistance = f;
        else if (k == "depthPrepass")         c.render.depthPrepass = b;
        else if (k == "sortOpaque")           c.render.sortOpaque = b;
        else if (k == "animLod")              { c.render.animLod = b; gDbgSkinLod = b; }
        else if (k == "dynamicResolution")    c.render.dynamicResolution = b;
        else if (k == "targetFps")            c.render.targetFps = f;
        else if (k == "maxFramesInFlight")    c.render.maxFramesInFlight = (int)v;
        else if (k == "foliageEnabled")       c.foliage.enabled = b;
        else if (k == "foliageInstancing")    c.foliage.instancing = b;
        else if (k == "foliageLodDistance")   c.foliage.lodDistance = f;
        else if (k == "foliageFullDistance")  c.foliage.fullDistance = f;
        else if (k == "foliageSmallDistance") c.foliage.smallDistance = f;
        else if (k == "foliageMidDistance")   c.foliage.midDistance = f;
        else if (k == "foliageTreeDistance")  c.foliage.treeDistance = f;
        else if (k == "foliageMinDensity")    c.foliage.minDensity = f;
        else if (k == "foliageShadows")       c.foliage.shadows = b;
    }
    c.profile = name;
    LOGW("[Profile] '%s' applied (%d keys)", name, (int)it->second.size());
    return true;
}

bool EngineSettings_load(const char* resPath) {
    if (!resPath || !resPath[0]) return false;
    char* buf = nullptr; int sz = 0;
    if (!FileSystem::readFile(resPath, &buf, &sz)) return false;
    mtoml::Result r;
    const bool ok = mtoml::parse(std::string(buf, (size_t)sz), r, /*firstHeaderIsLabel=*/false);
    FileSystem::freeBuffer(buf);
    if (!ok) { LOGE("%s: %s", resPath, r.err.c_str()); return false; }

    gSettings = EngineSettings{};   // reset to defaults

    if (const mj::Value* s = r.root.get("Shadow")) {
        EngineSettings& c = gSettings;
        c.shadow.enabled     = B(s, "enabled",       c.shadow.enabled);
        c.shadow.resolution  = I(s, "resolution",    c.shadow.resolution);
        c.shadow.strength    = F(s, "strength",      c.shadow.strength);
        c.shadow.bias        = F(s, "bias",          c.shadow.bias);
        c.shadow.biasMeters  = F(s, "biasMeters",    c.shadow.biasMeters);
        c.shadow.ambientFill = F(s, "ambientFill",   c.shadow.ambientFill);
        c.shadow.radius      = F(s, "radius",        c.shadow.radius);
        c.shadow.pcfRadius   = F(s, "pcfRadius",     c.shadow.pcfRadius);
        c.shadow.updateEvery = I(s, "updateEvery",   c.shadow.updateEvery);
        c.shadow.midRadius     = F(s, "midRadius",     c.shadow.midRadius);
        c.shadow.midResolution = I(s, "midResolution", c.shadow.midResolution);
        c.shadow.midBias       = F(s, "midBias",       c.shadow.midBias);
        c.shadow.farRadius     = F(s, "farRadius",     c.shadow.farRadius);
        c.shadow.farResolution = I(s, "farResolution", c.shadow.farResolution);
        c.shadow.farBias       = F(s, "farBias",       c.shadow.farBias);
    }

    if (const mj::Value* rd = r.root.get("Render")) {
        EngineSettings& c = gSettings;
        c.render.shadowEnabled   = B(rd, "shadowEnabled",   c.render.shadowEnabled);
        c.render.skyboxEnabled   = B(rd, "skyboxEnabled",   c.render.skyboxEnabled);
        c.render.fxaaEnabled     = B(rd, "fxaaEnabled",     c.render.fxaaEnabled);
        c.render.msaa            = I(rd, "msaa",            c.render.msaa);
        c.render.maxTextureSize  = I(rd, "maxTextureSize",  c.render.maxTextureSize);
        c.render.compressedTextures = B(rd, "compressedTextures", c.render.compressedTextures);
        c.render.resolutionScale = F(rd, "resolutionScale", c.render.resolutionScale);
        PostFX::Get().resolutionScale = c.render.resolutionScale;   // PostFX draws the 3D scene at this fraction of the screen
        c.render.lodEnabled      = B(rd, "lodEnabled",      c.render.lodEnabled);
        c.render.lodDistance     = F(rd, "lodDistance",     c.render.lodDistance);
        c.render.lodCell         = F(rd, "lodCell",         c.render.lodCell);
        c.render.drawDistance    = F(rd, "drawDistance",    c.render.drawDistance);
        c.render.sortOpaque      = B(rd, "sortOpaque",      c.render.sortOpaque);
        c.render.depthPrepass    = B(rd, "depthPrepass",    c.render.depthPrepass);
        c.render.cullMinAngle    = F(rd, "cullMinAngle",    c.render.cullMinAngle);
        c.render.animLod         = B(rd, "animLod",         c.render.animLod);
        c.render.animLodFull     = F(rd, "animLodFull",     c.render.animLodFull);
        c.render.animLodHalf     = F(rd, "animLodHalf",     c.render.animLodHalf);
        c.render.animLodLow      = F(rd, "animLodLow",      c.render.animLodLow);
        gDbgSkinLod  = c.render.animLod;                                   // the animation pre-pass (WorldRender.cpp) reads these
        gDbgAnimLod0 = c.render.animLodFull;
        gDbgAnimLod1 = c.render.animLodHalf > gDbgAnimLod0 ? c.render.animLodHalf : gDbgAnimLod0;
        gDbgAnimLod2 = c.render.animLodLow  > gDbgAnimLod1 ? c.render.animLodLow  : gDbgAnimLod1;
        c.render.dynamicResolution  = B(rd, "dynamicResolution",  c.render.dynamicResolution);
        c.render.targetFps          = F(rd, "targetFps",          c.render.targetFps);
        c.render.minResolutionScale = F(rd, "minResolutionScale", c.render.minResolutionScale);
        c.render.maxResolutionScale = F(rd, "maxResolutionScale", c.render.maxResolutionScale);
        c.render.maxFramesInFlight  = I(rd, "maxFramesInFlight",  c.render.maxFramesInFlight);
        c.render.shadowFilterTaps   = F(rd, "shadowFilterTaps",   c.render.shadowFilterTaps);
        c.render.shaderVariants     = B(rd, "shaderVariants",     c.render.shaderVariants);
        if (const char* pn = mj::getStr(rd, "profile", nullptr)) c.profile = pn;
    }

    if (const mj::Value* fo = r.root.get("Foliage")) {
        auto& f = gSettings.foliage;
        f.enabled          = B(fo, "enabled",          f.enabled);
        f.instancing       = B(fo, "instancing",       f.instancing);
        f.lodDistance      = F(fo, "lodDistance",      f.lodDistance);
        f.fullDistance     = F(fo, "fullDistance",     f.fullDistance);
        f.smallDistance    = F(fo, "smallDistance",    f.smallDistance);
        f.midDistance      = F(fo, "midDistance",      f.midDistance);
        f.treeDistance     = F(fo, "treeDistance",     f.treeDistance);
        f.minDensity       = F(fo, "minDensity",       f.minDensity);
        f.shadows          = B(fo, "shadows",          f.shadows);
        f.shadowMinHeight  = F(fo, "shadowMinHeight",  f.shadowMinHeight);
        f.shadowMaxCascade = F(fo, "shadowMaxCascade", f.shadowMaxCascade);
    }

    // the profiles: every key a profile table lists is remembered (numbers; booleans as 0 / 1), then the chosen one is applied over the base values
    {
        static const char* kKeys[] = {
            "resolutionScale", "maxTextureSize", "shadowEnabled", "shadowRadius", "shadowMidRadius", "shadowFarRadius", "shadowUpdateEvery",
            "shadowPcfRadius", "shadowFilterTaps", "lodDistance", "lodCell", "drawDistance", "depthPrepass", "sortOpaque", "animLod",
            "dynamicResolution", "targetFps", "maxFramesInFlight", "foliageEnabled", "foliageInstancing", "foliageLodDistance",
            "foliageFullDistance", "foliageSmallDistance", "foliageMidDistance", "foliageTreeDistance", "foliageMinDensity", "foliageShadows" };
        static const char* kTables[][2] = { {"low", "ProfileLow"}, {"balanced", "ProfileBalanced"}, {"high", "ProfileHigh"} };
        for (auto& t : kTables) {
            const mj::Value* pt = r.root.get(t[1]); if (!pt) continue;
            std::map<std::string, double>& m = gSettings.profiles[t[0]];
            for (const char* k : kKeys) {
                if (!Has(pt, k)) continue;
                const double a = mj::getNum(pt, k, -9998.0), b = mj::getNum(pt, k, -9997.0);
                if (a == b) m[k] = a;                              // a number
                else m[k] = mj::getBool(pt, k, false) ? 1.0 : 0.0;   // a boolean
            }
        }
        EngineSettings_applyProfile(gSettings.profile.c_str());
    }

    applyGraphicsTable(r.root.get("Graphics"));

    if (const mj::Value* u = r.root.get("Ui")) {
        auto& c = gSettings.ui;
        c.refW          = F(u, "referenceWidth",  c.refW);
        c.refH          = F(u, "referenceHeight", c.refH);
        c.scaleToScreen = B(u, "scaleToScreen",   c.scaleToScreen);
        const std::string sm = mj::getStr(u, "scaleMode", "fit");
        c.scaleMode = sm == "width" ? 1 : sm == "height" ? 2 : 0;
    }

    if (const mj::Value* d = r.root.get("Physics")) {
        int steps = I(d, "collisionSteps", gSettings.physics.collisionSteps);
        gSettings.physics.collisionSteps = steps < 1 ? 1 : (steps > 16 ? 16 : steps);       // 1..16: fewer = cheaper and may drop part of a move in a tight spot; more = exact in a crowd of surfaces
    }
    if (const mj::Value* d = r.root.get("Debug")) {
        auto& c = gSettings.debug;
        c.showFps     = B(d, "showFps",     c.showFps);
        c.showProfiler = B(d, "showProfiler", c.showProfiler);
        c.showHp      = B(d, "showHp",      c.showHp);
        c.shadowDebug = B(d, "shadowDebug", c.shadowDebug);
        gDebugDrawColliders = B(d, "draw-colliders", false);   // draws a wireframe of every collider of the scene (world/WorldRender.cpp)
    }

    gBaseGraphics = gSettings.graphics; gBaseShadow = gSettings.shadow; gBasePost = PostFX::Get(); gHaveBase = true;
    gSettings.loaded = true;
    LOGI("Loaded '%s': shadow=%s fov=%.2f", resPath, gSettings.shadow.enabled ? "ON" : "OFF", gSettings.camera.fovDefault);
    EngineSettings_apply();
    return true;
}

// =============================================================================
void EngineSettings_apply() {
    // engine_config.toml [Graphics] -> gLightData (which LightSystem_apply() uploads to the scene shader every frame). Precedence: a key that is
    // actually present in the file wins over world.lgt; if world.lgt never loaded, the settings (with their defaults) supply everything.
    // Called after the settings load AND again after every LightSystem_load(), because that call resets gLightData and would otherwise wipe these.
    const bool all = !gLightData.loaded;
    if (all || gSettings.graphics.hasExposure)   gLightData.exposure   = gSettings.graphics.exposure;
    if (all || gSettings.graphics.hasGamma)      gLightData.gamma      = gSettings.graphics.gamma;
    if (all || gSettings.graphics.hasFogDensity) gLightData.fogDensity = gSettings.graphics.fogDensity;
    if (gSettings.graphics.hasAmbient) gLightData.ambientIntensity = gSettings.graphics.ambientIntensity;
    if (gSettings.graphics.hasSun)     gLightData.dirIntensity     = gSettings.graphics.sunIntensity;
    if (all || gSettings.graphics.hasFogColor)
        for (int i = 0; i < 3; i++) gLightData.fogColor[i] = gSettings.graphics.fogColor[i];
    if (gSettings.graphics.hasSunDirection)
        for (int i = 0; i < 3; i++) gLightData.dirDir[i] = gSettings.graphics.sunDirection[i];
    if (gSettings.graphics.hasSunColor)
        for (int i = 0; i < 3; i++) gLightData.dirColor[i] = gSettings.graphics.sunColor[i];
    if (gSettings.graphics.hasAmbientColor)
        for (int i = 0; i < 3; i++) gLightData.ambientColor[i] = gSettings.graphics.ambientColor[i];
}

void EngineSettings_beginScene() {
    if (!gHaveBase) return;
    gSettings.graphics = gBaseGraphics;
    gSettings.shadow   = gBaseShadow;
    PostFX::Get()      = gBasePost;
}

bool EngineSettings_applyEnvironment(const char* resPath) {
    if (!resPath || !resPath[0]) return false;
    char* buf = nullptr; int sz = 0;
    if (!FileSystem::readFile(resPath, &buf, &sz)) { LOGW("Environment: '%s' not found - the engine_config.toml look stays", resPath); return false; }
    mtoml::Result r;
    const bool ok = mtoml::parse(std::string(buf, (size_t)sz), r);      // the first [Header] is the file's label
    FileSystem::freeBuffer(buf);
    if (!ok) { LOGW("Environment: %s: %s - the engine_config.toml look stays", resPath, r.err.c_str()); return false; }

    // keys at the top or in any of the sections [Lighting] [Fog] [Sky] [Surface] [Grading] [Post]: the names are the [Graphics] keys of engine_config.toml
    applyGraphicsTable(&r.root);
    static const char* const kSections[] = {"Lighting", "Fog", "Sky", "Surface", "Grading", "Post"};
    for (const char* name : kSections) applyGraphicsTable(r.root.get(name));
    if (const mj::Value* sh = r.root.get("Shadow")) {                    // the two shadow knobs that belong to the look
        gSettings.shadow.strength    = F(sh, "strength",    gSettings.shadow.strength);
        gSettings.shadow.ambientFill = F(sh, "ambientFill", gSettings.shadow.ambientFill);
    }
    EngineSettings_apply();
    LOGI("Environment: applied '%s'", resPath);
    return true;
}
