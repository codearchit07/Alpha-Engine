# Stage 8 part 2b — plan submission, FramePlan v3, lowering (extends GraphicsUpload_8_2a.md)

Design: GraphicsUpload_8_2_Design.md (D-1..D-7 as proposed). FramePlan contract is now **version 3**; every backend must return 3 from `planContractVersion` (a mismatch refuses the context, as before).

## FramePlan v3 (shared/graphics/FramePlan.h)
- `DrawCmd {geometry, MaterialKey, firstVertex, vertexCount, instanceCount, modelIndex, paletteOffset, paletteVecs, sortKey}`. `MaterialKey {texture, flags}`; flags `kMatAlphaTest | kMatSkinned | kMatPhaseAlpha`. No material object exists: the backend derives variant and state from the key. Geometry is non-indexed triangles (PosNormalUv8), so the old firstIndex/indexCount became firstVertex/vertexCount (no index flag until indexed meshes exist).
- `FramePlan` adds `transforms` (count x 16 floats, column-major), `palette` (vec4 count x 4 floats). `modelIndex = -1` means world-space vertices (baked chunks). A skinned draw has `paletteOffset >= 0` and `paletteVecs > 0`; a non-skinned draw has -1 / 0.
- Pass kinds in a submitted plan: Shadow and Scene only. Opaque and Alpha are separate Scene passes in graph order; alpha draws carry `kMatPhaseAlpha`.

## Submission (shared/graphics/GfxPlanSubmit.h, IGraphicsService::submitPlan)
- Value data in service handles: `SubmittedDraw {GeometryHandle, TextureHandle, flags, ranges, modelIndex, palette range, sortKey}`, `SubmittedPass`, `PlanSubmission` (pointers valid for the call only). Limits: 8 passes, 2^20 draws per pass, 2^20 transforms, 2^22 palette vecs.
- Legal exactly where `renderScene` is (FrameOpen); other states are counted misuses (same kinds as renderScene). One accepted submission per frame: a second call returns false and counts `submitsRejected`. A shape violation (limits, bad pass kind, null array with nonzero count) rejects the whole call and stages nothing, so the frame can still take a valid submission.
- Per draw (dropped and counted, never executed): bad/stale/foreign geometry or texture handle -> `drawsDroppedHandle` (a foreign handle is also an invariant, as for textures); geometry or texture not Ready -> `...State`; empty range, not whole triangles, range past the geometry's vertex count (overflow-safe) -> `...Range`; unknown flag bits, modelIndex out of the table, non-finite matrix, skinned draw without a valid finite palette range, palette fields on a static draw -> `...Data`. Finite tests are bit tests (they survive -ffast-math).
- Accepted draws are resolved to backend ids and staged (exec-only); `sealPlan` copies them into the arena and pins every geometry and texture id through `ResourcePins`. `flushDestroyQueue` and the drain now also treat ids referenced by staged-but-unsealed work as in use (new `isReferencedNow`), so a destroy between submitPlan and endFrame cannot free an id the plan is about to use.
- `beginFrame` clears staged work, so an aborted frame leaks nothing into the next plan.

## Lowering (extension/graphics/render/PlanLowering.h)
`lowerToSubmission(RenderPlan, IPlanResourceResolver, LoweredPlan&, LowerReport&)`; the resolver now returns `GeometryHandle` for chunks (index, lod) and dynamic meshes, and has no material method. Unresolved geometry drops the draw (`droppedGeometry`). The Ui pass is not submitted (the UI uses the segment path). `LoweredPlan::view()` is the `PlanSubmission`.

## NullBackend
`execute` validates every draw of a v3 plan (geometry alive and in range, texture alive and of the right kind, every id listed in `resources`, modelIndex and palette bounds) and records it deep-copied in `drawLog` (with the matrix and palette slice). Any inconsistency is a `violation`.

## Tests
test_stage82b_submit (1,608 checks): acceptance and field fidelity, frame-state rule, 21 deliberately broken draws classified exactly, shape limits, pins across stage/seal/execute (destroy between submit and finish), aborted frame, context loss mid-frame (new native id), 40 randomized rounds against a model. test_stage8_render: lowering rewritten for the submission, plus a scene -> lowering -> uploaded geometry -> submitPlan -> sealed plan integration. 10 injected defects in submitPlan/sealing were each caught (an 11th mutant, not clearing the staged flag at seal, is equivalent because beginFrame clears it).

## Not covered / limits
No real backend draws anything yet (Stage 9): the NullBackend only checks consistency. Skin attributes per vertex are still not in the layout; the palette is a per-draw range. Clang/NDK/ARM64: not run here.
