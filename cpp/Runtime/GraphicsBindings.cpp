// =============================================================================
// Runtime/GraphicsBindings.cpp — Graphics.* for GScript: live control of the look of the game.
//
//   Graphics.SetBloom(true);  Graphics.SetBloomIntensity(0.8);  Graphics.SetBloomThreshold(0.6);
//   Graphics.SetVignette(0.3);  Graphics.SetChromatic(0.002);  Graphics.SetGrain(0.03);
//   Graphics.SetSharpen(0.25);  Graphics.SetExposure(0.95);  Graphics.SetGamma(2.2);  Graphics.SetFog(0.005);
//   Graphics.SetSun(1.1);  Graphics.SetAmbient(0.4);
//
// Defaults come from the "graphics" block of engine_config.toml (bloom, bloomIntensity, bloomThreshold, bloomSoftKnee,
// bloomRadius, vignette, chromatic, grain, sharpen); these calls change them at runtime.
// Post effects are engine/PostFX.cpp. Everything is a plain setter/getter — no per-frame cost until used.
// =============================================================================
#include "ScriptAPI.h"
#include "ScriptBindings.h"
#include "render/PostFX.h"
#include "Runtime/EngineFacade.h"

namespace ScriptBindings {

void RegisterGraphicsAPI() {
    using ScriptAPI::Type;
    using ScriptAPI::Call;
    using ScriptAPI::BindStatic;
    const char* G = "Graphics";
    auto& P = PostFX::Get();

    BindStatic(G, "SetBloom",          Type::Void, {{Type::Bool,  "on"}},    [](Call& c) { PostFX::Get().bloom = c.GetBool(0); });
    BindStatic(G, "Bloom",             Type::Bool, {},                       [](Call& c) { c.ReturnBool(PostFX::Get().bloom); });
    BindStatic(G, "SetBloomIntensity", Type::Void, {{Type::Float, "v"}},     [](Call& c) { PostFX::Get().bloomIntensity = c.GetFloat(0); });
    BindStatic(G, "BloomIntensity",    Type::Float, {},                      [](Call& c) { c.ReturnFloat(PostFX::Get().bloomIntensity); });
    BindStatic(G, "SetBloomThreshold", Type::Void, {{Type::Float, "v"}},     [](Call& c) { PostFX::Get().bloomThreshold = c.GetFloat(0); });
    BindStatic(G, "BloomThreshold",    Type::Float, {},                      [](Call& c) { c.ReturnFloat(PostFX::Get().bloomThreshold); });
    BindStatic(G, "SetBloomRadius",    Type::Void, {{Type::Float, "v"}},     [](Call& c) { PostFX::Get().bloomRadius = c.GetFloat(0); });
    BindStatic(G, "SetVignette",       Type::Void, {{Type::Float, "v"}},     [](Call& c) { PostFX::Get().vignette = c.GetFloat(0); });
    BindStatic(G, "Vignette",          Type::Float, {},                      [](Call& c) { c.ReturnFloat(PostFX::Get().vignette); });
    BindStatic(G, "SetChromatic",      Type::Void, {{Type::Float, "v"}},     [](Call& c) { PostFX::Get().chromatic = c.GetFloat(0); });
    BindStatic(G, "SetGrain",          Type::Void, {{Type::Float, "v"}},     [](Call& c) { PostFX::Get().grain = c.GetFloat(0); });
    BindStatic(G, "SetSharpen",        Type::Void, {{Type::Float, "v"}},     [](Call& c) { PostFX::Get().sharpen = c.GetFloat(0); });
    BindStatic(G, "PostFXAvailable",   Type::Bool, {},                       [](Call& c) { c.ReturnBool(PostFX::Available()); });

    // scene lighting / tone mapping (already live in the engine; exposed here so one script can drive the whole look)
    BindStatic(G, "SetExposure", Type::Void, {{Type::Float, "v"}}, [](Call& c) { EngineFacade::Lighting::SetExposure(c.GetFloat(0)); });
    BindStatic(G, "Exposure",    Type::Float, {},                  [](Call& c) { c.ReturnFloat(EngineFacade::Lighting::Exposure()); });
    BindStatic(G, "SetGamma",    Type::Void, {{Type::Float, "v"}}, [](Call& c) { EngineFacade::Lighting::SetGamma(c.GetFloat(0)); });
    BindStatic(G, "SetFog",      Type::Void, {{Type::Float, "density"}}, [](Call& c) { EngineFacade::Lighting::SetFogDensity(c.GetFloat(0)); });
    BindStatic(G, "Fog",         Type::Float, {},                  [](Call& c) { c.ReturnFloat(EngineFacade::Lighting::FogDensity()); });
    BindStatic(G, "SetSun",      Type::Void, {{Type::Float, "v"}}, [](Call& c) { EngineFacade::Lighting::SetSunIntensity(c.GetFloat(0)); });
    BindStatic(G, "SetAmbient",  Type::Void, {{Type::Float, "v"}}, [](Call& c) { EngineFacade::Lighting::SetAmbient(c.GetFloat(0)); });
    (void)P;
}

} // namespace ScriptBindings
