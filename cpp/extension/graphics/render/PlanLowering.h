// extension/graphics/render/PlanLowering.h — lowers a RenderPlan to the value data IGraphicsService::submitPlan takes (Stage 8.2b).
// The planner decides what is drawn; the layer that owns GPU resources (an IPlanResourceResolver) says which uploaded GeometryHandle
// holds a chunk or a dynamic mesh. A draw whose geometry cannot be resolved is dropped and counted. Materials are keys carried in the draw
// (texture handle + flags); the extension resolves handles to backend ids and validates every draw when the submission is accepted.
#pragma once
#include <cstdint>
#include <vector>
#include "extension/graphics/render/ScenePlanner.h"
#include "shared/graphics/FramePlan.h"
#include "shared/graphics/GfxPlanSubmit.h"

namespace gfx { namespace render {

class IPlanResourceResolver {
public:
    virtual ~IPlanResourceResolver() = default;
    // null handle = cannot be resolved (the draw is dropped). Called on the thread that lowers the plan; must not call back into the lowering.
    virtual GeometryHandle chunkGeometry(uint32_t chunkIndex, bool lod) = 0;
    virtual GeometryHandle dynamicGeometry(MeshHandle mesh) = 0;
};

struct LowerReport {
    uint32_t passes = 0, draws = 0, droppedGeometry = 0;
};

// Owns the storage a PlanSubmission points into. view() is valid while this object lives and is not modified.
struct LoweredPlan {
    std::vector<SubmittedDraw> draws;
    std::vector<SubmittedPass> passes;
    std::vector<float> transforms;     // 16 floats each
    std::vector<float> palette;        // 4 floats per vec4
    SceneEnv env; bool hasEnv = false; // stage 9.3a: the caller sets the scene environment after lowering (the planner has no camera or lights)
    PlanSubmission view() const {
        PlanSubmission s;
        s.passes = passes.empty() ? nullptr : passes.data(); s.passCount = uint32_t(passes.size());
        s.transforms = transforms.empty() ? nullptr : transforms.data(); s.transformCount = uint32_t(transforms.size() / 16);
        s.palette = palette.empty() ? nullptr : palette.data(); s.paletteVecs = uint32_t(palette.size() / 4);
        s.env = hasEnv ? &env : nullptr;
        return s;
    }
};

// Shadow passes become PassKind::Shadow, Opaque and Alpha passes become PassKind::Scene (alpha draws carry kMatPhaseAlpha), the Ui pass is
// skipped: the UI reaches the backend through the UI segments. Pass order is the render graph's execution order.
inline bool lowerToSubmission(const RenderPlan& plan, IPlanResourceResolver& res, LoweredPlan& out, LowerReport& rep) {
    rep = LowerReport();
    out = LoweredPlan();
    if (!plan.graph.ok()) return false;
    out.palette = plan.palette;
    out.transforms.reserve(plan.transforms.size() * 16);
    for (const PlanTransform& t : plan.transforms) out.transforms.insert(out.transforms.end(), t.model, t.model + 16);
    std::vector<uint32_t> firstOf, countOf; std::vector<PassKind> kindOf;
    for (const PlannedPass& pp : plan.passes) {
        if (pp.phase == PassPhase::Ui) continue;
        const uint32_t first = uint32_t(out.draws.size());
        for (uint32_t k = 0; k < pp.drawCount; ++k) {
            const PlannedDraw& d = plan.draws[size_t(pp.firstDraw) + k];
            const GeometryHandle g = d.source == DrawSource::Chunk ? res.chunkGeometry(d.index, d.lod) : res.dynamicGeometry(d.mesh);
            if (!g.valid()) { ++rep.droppedGeometry; continue; }
            SubmittedDraw s;
            s.geometry = g; s.texture = d.texture;
            s.flags = uint16_t((d.alphaTest ? kMatAlphaTest : 0) | (d.skinned ? kMatSkinned : 0) | (pp.phase == PassPhase::Alpha ? kMatPhaseAlpha : 0));
            s.firstVertex = d.firstVertex; s.vertexCount = d.vertexCount;
            s.modelIndex = d.source == DrawSource::Dynamic ? d.transform : -1;
            if (d.skinned) { s.paletteOffset = d.paletteOffset; s.paletteVecs = d.paletteVecs; }
            s.sortKey = d.sortKey;
            out.draws.push_back(s);
        }
        firstOf.push_back(first); countOf.push_back(uint32_t(out.draws.size()) - first); kindOf.push_back(passKindOf(pp.phase));
    }
    for (size_t i = 0; i < firstOf.size(); ++i) {   // pointers last: the draw vector no longer reallocates
        SubmittedPass sp; sp.kind = kindOf[i]; sp.drawCount = countOf[i]; sp.draws = countOf[i] ? out.draws.data() + firstOf[i] : nullptr;
        out.passes.push_back(sp);
    }
    rep.passes = uint32_t(out.passes.size()); rep.draws = uint32_t(out.draws.size());
    return true;
}

}}  // namespace gfx::render
