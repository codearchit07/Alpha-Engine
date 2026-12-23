// world/ParticleDraw.h - the particle draw pass (see ParticleDraw.cpp).
#pragma once
#include "math/Vectors.h"

namespace TDWorld {
// Steps the particles by the frame time and draws them (call inside the scene pass, after the opaque geometry; VP column-major).
void drawParticles(const float* VP, const Vector3& camPos);
}
