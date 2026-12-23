// shared/graphics/BackendResourceId.h — opaque identifier of a backend-owned object (texture, mesh, material, target...).
// The extension, the FramePlan and the host treat it as a token: default = null, copy, compare, order (for containers).
// Its representation is private to the backend that issued it: a GLuint, a Vulkan handle or an index into a backend table
// are all legal and never visible here. Only a backend may build one from, or read, a raw value, through BackendIdAccess
// (tools/check_graphics_boundaries.py rule B5 rejects BackendIdAccess outside backends and shared/graphics/BackendResourceId.h).
#pragma once
#include <cstdint>

namespace gfx {

class BackendResourceId {
public:
    constexpr BackendResourceId() = default;
    constexpr bool isValid() const { return v_ != 0; }   // the null id means "no object / creation failed"
    friend constexpr bool operator==(BackendResourceId a, BackendResourceId b) { return a.v_ == b.v_; }
    friend constexpr bool operator!=(BackendResourceId a, BackendResourceId b) { return a.v_ != b.v_; }
    friend constexpr bool operator<(BackendResourceId a, BackendResourceId b) { return a.v_ < b.v_; }   // container ordering only, no meaning
private:
    friend struct BackendIdAccess;
    constexpr explicit BackendResourceId(uint64_t v) : v_(v) {}
    uint64_t v_ = 0;
};

// Backend-side construction and inspection. Not for the extension, the host or the engine.
struct BackendIdAccess {
    static constexpr BackendResourceId make(uint64_t v) { return BackendResourceId(v); }
    static constexpr uint64_t raw(BackendResourceId id) { return id.v_; }
};

}  // namespace gfx
