// =============================================================================
// world/ParticleSystem.h - short-lived billboard particles (hit leaves, sparks, dust ...): a reusable, data-driven effect.
//
//   ParticleMaterial  what the sprites look like: the texture + the blending (render side: world/ParticleDraw.cpp)
//   ParticleEmitter   a PRESET read from assets/Particles/<name>.toml: how many particles a burst spawns, their life, size, speed,
//                     spread cone, gravity, drag, spin, colours and fade (the values of one effect, no code)
//   Particle          the runtime state of one sprite: position, velocity, acceleration, rotation, angular velocity, age / lifetime,
//                     scale and colour
//   ParticleSystem    the pool of every live particle + the burst / step / build functions
//
// Particles are NOT scene nodes: they live in one fixed pool and are drawn as ONE batched triangle list per material (camera-facing quads),
// so a burst costs one draw call however many sprites it has.
//
//   position:  P += V dt      velocity:  V += A dt, then V *= (1 - drag dt)      alpha:  a = lerp(AlphaStart, AlphaEnd, age / lifetime)
//
// Threads: burst() is called from scripts (the sim thread), step() / build() from the GL thread; one mutex covers the pool.
// =============================================================================
#pragma once
#include "math/Vectors.h"
#include <string>
#include <vector>

namespace TDWorld {

struct ParticleMaterial {
    std::string  texture;                 // asset name of the sprite, e.g. "hit_leaf.png" ("" = flat colour quads)
    bool         additive  = false;       // glow blending instead of alpha blending
    bool         depthTest = true;        // hidden behind walls / bodies
    unsigned int texId     = 0;           // GL texture, resolved by the draw pass on the GL thread
    bool         texResolved = false;
};

struct ParticleEmitter {
    std::string      name;
    ParticleMaterial material;
    int   countMin = 12,    countMax = 20;        // particles per burst
    float lifeMin = 0.25f,  lifeMax = 0.45f;      // seconds
    float scaleMin = 0.08f, scaleMax = 0.16f;     // metres (the sprite's width / height) at birth
    float scaleEnd = 0.7f;                        // size at the end of its life, as a share of the start size
    float speedMin = 1.5f,  speedMax = 4.0f;      // m/s of the outward kick
    float spread = 70.f;                          // degrees: half angle of the cone around the burst direction (180 = every direction)
    float forward = 1.f;                          // 0..1: the share of the kick kept ALONG the burst direction (0.15 = the burst fans out sideways, hardly along it)
    float gravity = 2.5f;                         // m/s^2 downward ("slight")
    float drag = 2.0f;                            // 1/s: the share of the speed lost per second
    float spinMin = -360.f, spinMax = 360.f;      // degrees/s
    float colorA[3] = {0.18f, 0.62f, 0.12f};      // every particle gets a random mix of the two colours
    float colorB[3] = {0.45f, 0.85f, 0.20f};
    float alphaStart = 1.f, alphaEnd = 0.f;       // opacity over the lifetime
    float radius = 0.08f;                         // metres: the burst starts inside a ball of this radius around the point
};

struct Particle {
    Vector3 position, velocity, acceleration;
    float rotation = 0.f, angularVelocity = 0.f;  // radians, radians/s
    float age = 0.f, lifetime = 1.f;
    float scale = 0.1f;                           // birth size (the emitter's scaleEnd shrinks it)
    float color[3] = {1.f, 1.f, 1.f};
    const ParticleEmitter* emitter = nullptr;
    bool alive = false;
};

namespace ParticleSystem {

constexpr int kMaxParticles = 512;                // the pool: a burst that finds it full is dropped, never an allocation

// Parses a preset (the text of Particles/<name>.toml) and stores it under `name`. false + err on a toml error.
bool definePreset(const std::string& name, const std::string& tomlText, std::string& err);
bool hasPreset(const std::string& name);
// The emitter of a preset (nullptr if unknown): for tests and tools.
const ParticleEmitter* preset(const std::string& name);

// Spawns one burst of `name` at `position`, spreading around the unit vector `direction` (a surface normal, usually). Returns the count spawned.
int  burst(const std::string& name, const Vector3& position, const Vector3& direction);

// Advances every particle by dt seconds (GL thread, once per frame); expired ones are freed.
void step(float dt);

// One triangle list per material for the camera in `VP` (column-major view-projection): vertices of 9 floats (x y z u v r g b a).
struct Batch { ParticleMaterial* material = nullptr; std::vector<float> verts; };
void build(const float* VP, const Vector3& camPos, std::vector<Batch>& out);

int  liveCount();
void clear();

}  // namespace ParticleSystem
}  // namespace TDWorld
