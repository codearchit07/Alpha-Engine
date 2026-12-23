// extension/graphics/scene/SkinPrep.h — CPU bone-palette packing (Stage 7). Legacy API_packNodeBones: each column-major 4x4 skin matrix becomes
// three float4 rows (a 3x4 affine matrix), boneCount*3 vec4s per skeleton, clamped to maxBones. Animation evaluation stays in the engine.
#pragma once
#include <cstdint>
#include <vector>

namespace gfx { namespace scene {

// Appends the packed palette to `out`; returns the number of vec4s written (0 for no bones). `mats`: boneCount * 16 floats.
inline uint32_t packBonePalette(const float* mats, uint32_t boneCount, uint32_t maxBones, std::vector<float>& out) {
    if (!mats || boneCount == 0 || maxBones == 0) return 0;
    const uint32_t bc = boneCount > maxBones ? maxBones : boneCount;
    const size_t base = out.size();
    out.resize(base + size_t(bc) * 12);
    for (uint32_t b = 0; b < bc; ++b) {
        const float* m = mats + size_t(b) * 16; float* o = &out[base + size_t(b) * 12];
        o[0] = m[0]; o[1] = m[4]; o[2] = m[8];  o[3] = m[12];
        o[4] = m[1]; o[5] = m[5]; o[6] = m[9];  o[7] = m[13];
        o[8] = m[2]; o[9] = m[6]; o[10] = m[10]; o[11] = m[14];
    }
    return bc * 3;
}

}}  // namespace gfx::scene
