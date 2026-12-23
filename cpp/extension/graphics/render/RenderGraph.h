// extension/graphics/render/RenderGraph.h — CPU-only render graph (Stage 8). Declares the passes of a frame, the virtual resources they
// read/write and explicit ordering edges, validates the declaration and produces ONE deterministic execution order.
// Virtual resources (shadow map, scene colour) exist only for dependency checking: no GPU object is created or referenced here.
// Standard library + shared/graphics/GfxTypes.h (PassKind) only; no globals; at most 32 passes / 16 resources (bitset based, no allocation).
#pragma once
#include <cstdint>
#include "shared/graphics/GfxTypes.h"

namespace gfx { namespace render {

// Planner-level phase. PassKind (shared) has no opaque/alpha distinction; both map to PassKind::Scene and are told apart by their order
// in the plan (FramePlan v2 limitation, see docs/GraphicsRender_8.md).
enum class PassPhase : uint8_t { Shadow, Opaque, Alpha, Ui };
inline PassKind passKindOf(PassPhase p) {
    switch (p) { case PassPhase::Shadow: return PassKind::Shadow; case PassPhase::Ui: return PassKind::Ui; default: return PassKind::Scene; }
}
inline const char* phaseName(PassPhase p) {
    switch (p) { case PassPhase::Shadow: return "Shadow"; case PassPhase::Opaque: return "Opaque"; case PassPhase::Alpha: return "Alpha"; default: return "Ui"; }
}

enum class GraphResourceKind : uint8_t { ShadowMap, SceneColor };
using GraphPassId = uint32_t;
using GraphResId = uint32_t;
constexpr uint32_t kGraphMaxPasses = 32, kGraphMaxResources = 16;
constexpr uint32_t kGraphInvalid = 0xFFFFFFFFu;

enum class GraphError : uint8_t {
    None, BadId, TooMany, SelfEdge, Cycle,
    ReadBeforeWrite,     // a required read has no enabled writer ordered before the reader
    UnorderedWriters,    // two enabled writers of one resource are not ordered by a dependency
    kCount
};
inline const char* graphErrorName(GraphError e) {
    static const char* const n[] = {"None", "BadId", "TooMany", "SelfEdge", "Cycle", "ReadBeforeWrite", "UnorderedWriters"};
    return uint32_t(e) < uint32_t(GraphError::kCount) ? n[uint32_t(e)] : "?";
}

struct GraphCompile {
    GraphError error = GraphError::None;
    uint32_t order[kGraphMaxPasses] = {};        // enabled passes in execution order
    uint32_t count = 0;
    uint32_t optionalMissing[kGraphMaxPasses] = {};   // per pass: bitmask of resources read optionally that have no producer
    uint32_t errorPass = kGraphInvalid;          // the pass the error is about (when applicable)
    bool ok() const { return error == GraphError::None; }
};

class RenderGraph {
public:
    GraphPassId addPass(PassPhase phase, bool enabled = true) {
        if (nPass_ >= kGraphMaxPasses) { declError_ = GraphError::TooMany; return kGraphInvalid; }
        phase_[nPass_] = phase; enabled_[nPass_] = enabled; return nPass_++;
    }
    GraphResId addResource(GraphResourceKind kind) {
        if (nRes_ >= kGraphMaxResources) { declError_ = GraphError::TooMany; return kGraphInvalid; }
        kind_[nRes_] = kind; return nRes_++;
    }
    bool write(GraphPassId p, GraphResId r) { if (!okIds(p, r)) return false; writes_[p] |= 1u << r; return true; }
    bool read(GraphPassId p, GraphResId r, bool optional = false) {
        if (!okIds(p, r)) return false;
        (optional ? optReads_[p] : reads_[p]) |= 1u << r; return true;
    }
    // `p` must execute after `before` (explicit edge, e.g. blended geometry after opaque geometry).
    bool after(GraphPassId p, GraphPassId before) {
        if (p >= nPass_ || before >= nPass_) { declError_ = GraphError::BadId; return false; }
        if (p == before) { declError_ = GraphError::SelfEdge; return false; }
        explicit_[p] |= 1u << before; return true;
    }
    PassPhase phase(GraphPassId p) const { return p < nPass_ ? phase_[p] : PassPhase::Ui; }
    uint32_t passCount() const { return nPass_; }
    GraphResourceKind resourceKind(GraphResId r) const { return r < nRes_ ? kind_[r] : GraphResourceKind::SceneColor; }

    // Validates and orders the ENABLED passes. Resource edges: each enabled writer of R precedes each reader of R that it is not itself.
    GraphCompile compile() const {
        GraphCompile out;
        if (declError_ != GraphError::None) { out.error = declError_; return out; }
        uint32_t enabled = 0; for (uint32_t i = 0; i < nPass_; ++i) if (enabled_[i]) enabled |= 1u << i;
        uint32_t pred[kGraphMaxPasses] = {};            // direct predecessors (enabled passes only)
        for (uint32_t p = 0; p < nPass_; ++p) {
            if (!(enabled >> p & 1u)) continue;
            pred[p] |= explicit_[p] & enabled;
            for (uint32_t r = 0; r < nRes_; ++r) {
                if (!((reads_[p] | optReads_[p]) >> r & 1u)) continue;
                for (uint32_t w = 0; w < nPass_; ++w) if (w != p && (enabled >> w & 1u) && (writes_[w] >> r & 1u)) pred[p] |= 1u << w;
            }
        }
        // Kahn, lowest declaration index first among the ready passes (deterministic).
        uint32_t done = 0;
        while (out.count < popcount(enabled)) {
            uint32_t pick = kGraphInvalid;
            for (uint32_t p = 0; p < nPass_; ++p) if ((enabled >> p & 1u) && !(done >> p & 1u) && (pred[p] & ~done) == 0) { pick = p; break; }
            if (pick == kGraphInvalid) { out.error = GraphError::Cycle; return out; }
            out.order[out.count++] = pick; done |= 1u << pick;
        }
        // transitive reachability (reach[a] = passes that must run after a)
        uint32_t before[kGraphMaxPasses] = {};            // before[p] = every pass that must precede p
        for (uint32_t k = 0; k < out.count; ++k) { const uint32_t p = out.order[k]; uint32_t b = pred[p]; for (uint32_t q = 0; q < nPass_; ++q) if (pred[p] >> q & 1u) b |= before[q]; before[p] = b; }
        for (uint32_t r = 0; r < nRes_; ++r) {
            uint32_t ws[kGraphMaxPasses], nw = 0;
            for (uint32_t k = 0; k < out.count; ++k) if (writes_[out.order[k]] >> r & 1u) ws[nw++] = out.order[k];
            for (uint32_t i = 1; i < nw; ++i) if (!(before[ws[i]] >> ws[i - 1] & 1u)) { out.error = GraphError::UnorderedWriters; out.errorPass = ws[i]; return out; }
            for (uint32_t k = 0; k < out.count; ++k) {
                const uint32_t p = out.order[k];
                const bool req = reads_[p] >> r & 1u, opt = optReads_[p] >> r & 1u;
                if (!req && !opt) continue;
                bool produced = false; for (uint32_t i = 0; i < nw; ++i) if (ws[i] != p && (before[p] >> ws[i] & 1u)) produced = true;
                if (produced) continue;
                if (req) { out.error = GraphError::ReadBeforeWrite; out.errorPass = p; return out; }
                out.optionalMissing[p] |= 1u << r;
            }
        }
        return out;
    }

private:
    static uint32_t popcount(uint32_t v) { uint32_t n = 0; while (v) { v &= v - 1; ++n; } return n; }
    bool okIds(uint32_t p, uint32_t r) { if (p >= nPass_ || r >= nRes_) { declError_ = GraphError::BadId; return false; } return true; }
    PassPhase phase_[kGraphMaxPasses] = {};
    bool enabled_[kGraphMaxPasses] = {};
    uint32_t writes_[kGraphMaxPasses] = {}, reads_[kGraphMaxPasses] = {}, optReads_[kGraphMaxPasses] = {}, explicit_[kGraphMaxPasses] = {};
    GraphResourceKind kind_[kGraphMaxResources] = {};
    uint32_t nPass_ = 0, nRes_ = 0;
    GraphError declError_ = GraphError::None;
};

}}  // namespace gfx::render
