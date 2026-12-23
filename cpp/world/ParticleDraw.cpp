// world/ParticleDraw.cpp - the particle draw pass: steps the pool by the frame time and draws one batched triangle list per material
// through the Line3D renderer (an unlit, textured, vertex-coloured triangle program). See ParticleSystem.h.
#include "world/WorldInternal.h"
#include "world/ParticleSystem.h"
#include "world/ParticleDraw.h"
#include "render/LineRenderer.h"
#include <algorithm>
#include <chrono>

namespace TDWorld {

void drawParticles(const float* VP, const Vector3& camPos) {
    using Clock = std::chrono::steady_clock;
    static Clock::time_point last = Clock::now();
    const Clock::time_point now = Clock::now();
    const float dt = std::min(std::chrono::duration<float>(now - last).count(), 0.05f);    // a stalled frame must not fling the sprites
    last = now;

    ParticleSystem::step(dt);
    static std::vector<ParticleSystem::Batch> batches;
    ParticleSystem::build(VP, camPos, batches);
    for (ParticleSystem::Batch& b : batches) {
        if (!b.material || b.verts.empty()) continue;
        ParticleMaterial& m = *b.material;
        if (!m.texResolved) {                                              // loaded on the GL thread, at the first draw
            m.texResolved = true;
            m.texId = m.texture.empty() ? 0u : (unsigned int)API_loadTexture(m.texture.c_str());
        }
        LineDrawParams p;
        p.depthTest  = m.depthTest;
        p.depthWrite = false;
        p.additive   = m.additive;
        p.texture    = m.texId;
        API_drawLineTriangles(b.verts.data(), (int)(b.verts.size() / 9), p, VP);
    }
}

}  // namespace TDWorld
