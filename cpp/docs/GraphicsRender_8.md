# Stage 8 (part 1) — Render graph, scene planner and plan lowering (CPU side)

> **Superseded in part by Stage 8.2b (GraphicsUpload_8_2b.md):** lowering now produces a PlanSubmission (`lowerToSubmission`, geometry handles, no material resolver) and FramePlan is v3. Sections below describing `lowerToFramePlan`, `material()` and the `unrepresented*` counters are historical.

Status: implemented and verified on GCC 13 / x86-64 only. NOT verified: Clang, Android/NDK, ARM64 (owner runs `tools/validate_gfx_platform.sh`), real GL. Nothing in the running engine or in `GraphicsExtension` uses this code yet. Per the owner's decision ("graph now, upload as a separate step") mesh/material UPLOAD and the contract change it needs are NOT part of this step (section 6).

## 1. Scope chosen by the owner
Passes covered: Shadow, Opaque, Alpha, Ui marker, and skinned draws (bone-palette references). Deferred execution, fences, FramePacer (8.5), the OpenGL backend (9) and engine migration (10) are not touched.

## 2. What was inspected (nothing assumed)
| Finding | Where |
|---|---|
| `FramePlan` contract v2 already has `PassPlan{kind, drawCmds}` and `DrawCmd{mesh, material, firstIndex, indexCount, instanceCount, sortKey}`; `sealPlan()` currently writes `passes = nullptr` ("pass planning arrives with stage 8"). `IGfxBackend::execute` is already pure virtual (audit item 4 is done). | `shared/graphics/FramePlan.h`, `GraphicsExtension.cpp::sealPlan` |
| `PassKind` = {Shadow, Scene, Post, Ui}: no opaque/alpha distinction. `DrawCmd` has no model matrix, no bone-palette reference, no phase. | `shared/graphics/GfxTypes.h` |
| `IGfxBackend` can create TEXTURES only; there is no mesh/material creation, so a planner cannot obtain `BackendResourceId`s for geometry. `BackendResourceId` can only be built by a backend (`BackendIdAccess`, rule B5). | `IGfxBackend.h`, `BackendResourceId.h` |
| `PlanArena` is a trivially-destructible bump arena the extension owns per plan; `sealPlan` pins every id in `resources`. | `extension/graphics/PlanArena.h` |
| Scene input: Stage 7 `PreparedScene` (chunks + dynamic items + palettes) and `StaticBatchSet`. Legacy shadows: shadow-only chunk selection against the light frustum; alpha-tested foliage after opaque. | Stage 7, `render/DrawCalls.cpp` |

## 3. Architecture (header-only, `extension/graphics/render/`; no new `.cpp`)
| File | Role |
|---|---|
| `RenderGraph.h` | Declares passes (Shadow/Opaque/Alpha/Ui), virtual resources (shadow map, scene colour), read/write/optional-read and explicit `after` edges; `compile()` validates and returns ONE deterministic order (Kahn, lowest declaration index first). Errors: BadId, TooMany (32 passes / 16 resources), SelfEdge, Cycle, ReadBeforeWrite, UnorderedWriters. A disabled pass is removed; an optional read without producer is recorded, not an error. |
| `ScenePlanner.h` | `planScene(PreparedScene, StaticBatchSet, MeshStore, camera, PlannerConfig) -> RenderPlan`. Builds Shadow/Opaque/Alpha draw lists, orders them, runs them through the graph. |
| `PlanLowering.h` | `lowerToFramePlan(RenderPlan, IPlanResourceResolver, PlanArena, FramePlan&, LowerReport&)`: fills `passes`/`resources` (arena memory) in the v2 layout. The resolver (a port) supplies the `BackendResourceId`s; unresolved meshes drop the draw and are counted. |

Dependency boundaries: standard library, `shared/graphics` headers, Stage 7 scene headers and `extension/graphics/PlanArena.h`. No GL/EGL/Android/JNI, no `IGfxBackend`, no `IGraphicsService`. `shared/graphics` is byte-identical to the Stage 5 tree; `IUiRecorder`, `IGfxBackend`, `FramePlan`, `GraphicsExtension`, UiRecorder, FontManager, the scene layer and `core/Batch.*` are unchanged. No process-wide mutable state (the guard's probe instantiates graph, planner and lowering).

## 4. Planner behaviour (each point is tested)
- **Passes in the plan:** execution order comes from the graph: Shadow -> Opaque -> Alpha -> Ui. A pass with no draws is not planned (Shadow also needs `shadows` on); the Ui marker (0 draws, UI keeps its own segment path) is present unless `uiPass` is off.
- **Classification:** a static chunk is alpha when its batch flag says so; a dynamic mesh part is alpha when its material has `alphaCut > 0` or a textured material is not known-opaque. Every camera-collected chunk and dynamic part lands in exactly one of Opaque/Alpha.
- **Opaque order:** chunks first in cull order (nearest first when the cull settings asked), then dynamic parts grouped by (not skinned, skinned), texture, source index and part. **Alpha order:** strictly back to front by squared distance of the chunk centre / item sphere centre (ties by source, index, part). This is NEW: legacy alpha ordering was not distance sorted.
- **Shadow:** every baked chunk (whether or not the camera sees it: the legacy "shadow-only chunk" idea) and every collected dynamic item with `castsShadow` whose bounding sphere meets the light frustum (legacy frustum code on the light view-projection) and, if `shadowMaxDistance > 0`, lies within it (sphere radius included). Alpha-tested casters keep their texture. Chunks cast with full detail (no LOD).
- **Skinned:** a dynamic draw whose item has a palette is `skinned`, carries `paletteOffset/paletteVecs` into `RenderPlan::palette` (a copy), in every pass it appears in.
- **Ranges:** chunks draw the full or LOD vertex range; dynamic parts draw `[part.start, part.count rounded down to a triangle multiple)` (non-indexed triangle lists; a part under 3 vertices is skipped and counted).
- **Keys:** `sortKey` bits 63..62 phase, 61 dynamic, 60 skinned, 59..40 texture index, 39..0 tie-breaker (rank or index/part); increasing key = execution order inside Opaque and Shadow; Alpha's key is its back-to-front rank.
- **Limits and input:** `maxDraws` (default 65,536) bounds the plan (`overCap` counted); non-finite camera, non-finite or negative `shadowMaxDistance`, and (when shadows are on) a non-finite light matrix are rejected (bit-level tests, safe under -ffast-math); an out-of-range chunk index is counted (`badChunk`), a mesh destroyed between collection and planning is counted (`staleMesh`) and skipped.
- **Value-only plan:** `RenderPlan` holds handles, indices, matrices and copied palettes. Destroying meshes/proxies or re-baking afterwards cannot change it (tested by memcmp). Same inputs give a byte-identical plan.

## 5. Lowering to FramePlan v2 and what v2 cannot carry
`DrawCmd` receives mesh, material, `firstIndex = firstVertex`, `indexCount = vertexCount` (the meshes are NON-indexed: the names are reused as a vertex range), `instanceCount = 1`, `sortKey`. `resources` is the sorted, unique list of every mesh/material id used. What FramePlan v2 cannot express is REPORTED, not hidden (`LowerReport`): per-draw model matrix (`unrepresentedTransforms`), bone-palette offset (`unrepresentedPalettes`), opaque-vs-alpha phase (`unrepresentedPhases`: both are `PassKind::Scene`, distinguished only by order). So lowering today is faithful for chunks and geometry identity, and lossy for dynamic items: that is the reason a contract change is needed.

## 6. NOT done (the separate "upload" step, needs the owner's approval before any shared change)
1. **Mesh/material upload.** `IGfxBackend`/`IGraphicsService` need `createMesh`/`createMaterial`-style entry points (or a combined geometry-upload call) so a `BackendResourceId` exists for chunks and meshes; `GraphicsExtension` must own those handles (pinned like textures, recreated after context loss from retained CPU data). Not designed in code here.
2. **FramePlan v3** (bump `kContractVersion`, backend version check already exists): `DrawCmd` + {phase or blend flag, model-matrix index, palette offset/count, vertex-vs-index flag}; a transform table and palette table in the arena; `PassKind::Scene` split or a `phase` field.
3. **Extension integration:** `renderScene` (or a new submit call) must accept a `RenderPlan`/lowered passes and `sealPlan` must embed them (today it writes `passes = nullptr`), adding the draws' resources to `frameRefs_` so the pin mechanism covers them.
4. **Shadow casters outside the camera view** exist only for baked chunks; dynamic items reach the planner only when the camera collected them (a collector option for shadow-only dynamics is future work).
5. Render targets: shadow map and scene colour are virtual graph nodes only; `IGfxBackend` has no render-target creation, no post pass planning (PassKind::Post is unused), no cascade support.

## 7. Limitations and not verified
Skinned items without a pose draw in bind pose (the collector only records palettes it has); no instancing (`instanceCount` is always 1); no per-draw sorting by material across passes beyond the key; performance not measured; sanitizers x86-64 glibc only; the legacy renderer keeps drawing everything (not wired).
