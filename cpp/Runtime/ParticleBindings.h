#pragma once
// =============================================================================
// Runtime/ParticleBindings.h  -  the script side of the particle system (world/ParticleSystem.h)
//
//   Particles.Burst("hit_leaf", position, direction);
//
// Spawns one burst of the preset assets/Particles/<name>.toml at `position`, spreading around the unit vector `direction` (a surface
// normal, usually). The preset file is read the first time its name is used; an unknown or broken preset logs one warning and spawns nothing.
// =============================================================================
namespace ParticleBindings {
    void registerAll();
}
