// extension/graphics/FiniteBits.h - the finite-value test the core extension uses to validate host floats. Standard library only, no globals.
// Core-owned on purpose: GraphicsExtension must not include anything from the optional scene/ and render/ utilities (rule B7).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace gfx {

// True when every float is finite. Tested on the BITS through a pointer: buildA7.sh uses -ffast-math and recent Clang then treats
// by-value floats as never NaN/inf (found by the Stage 6 device run), so no library helper and no by-value parameter is used.
inline bool allFiniteBits(const float* f, size_t n) {
    for (size_t i = 0; i < n; ++i) { uint32_t b; std::memcpy(&b, f + i, sizeof b); if ((b & 0x7F800000u) == 0x7F800000u) return false; }
    return true;
}

}  // namespace gfx
