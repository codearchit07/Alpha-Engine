# Stage 7 — Scene store, static batching, culling, LOD and skin preparation (CPU side)

Status: implemented and verified on GCC 13 / x86-64 only. NOT verified: Clang, Android/NDK, ARM64 (the owner runs `tools/validate_gfx_platform.sh`), real GL, performance. Nothing in the running engine uses this code yet: the legacy path (`render/*`, `world/*`, `core/Batch.*`) is untouched and still draws everything.

## 1. Scope chosen by the owner
"Full roadmap Stage 7": scene store (retained proxies, K-D1) + collector + culling + LOD + batching + skin preparation. The roadmap's mesh/material/skin RESOURCES were never built in Stage 6 (Stage 6 was text only), so Stage 7 adds the smallest backend-neutral CPU descriptions the scene needs (`MeshDesc`/`MaterialDesc`). They are CPU data, not GPU resources.

## 2. What was inspected (nothing assumed)
| Legacy piece | Where | Ported as |
|---|---|---|
| Frustum planes from a column-major view-projection + sphere test | `render/FrustumCulling.cpp` | `SceneMath.h` (identical formulas; tests compare 4,000 random spheres/200 matrices bit-for-bit) |
| Node model matrix `T * Ry(yaw) * Rx * Rz * S` | `nodes/NodeMatrix.cpp`, `math/MatrixMath.cpp` | `SceneMath.h::modelMatrix` (bit-identical in tests) |
| Static bake: world-space transform, inverse-scale normals, buckets (cell x, cell z, texture), cell doubling up to 4 attempts, bounding sphere + 0.1 m, alpha flag, vertex-clustering LOD for chunks >= 900 verts when < 3/4 | `render/StaticBatching.cpp` | `StaticBatcher.h` |
| Chunk culling: frustum, draw distance, projected size, LOD beyond lodDistance, nearest-first order in 16 (squared) steps | `render/DrawCalls.cpp` | `SceneCull.h::cullChunks` (compared with a verbatim copy of the legacy loop on 300 random scenes) |
| Per-node sphere test (AABB scaled/translated, +0.2 m, rotation ignored) | `render/MeshSkinning.cpp::API_isNodeVisible` | `SceneCull.h::proxyVisible` |
| Bone palette: 3x4 rows per bone, clamped to MAX_BONES (72) | `render/MeshSkinning.cpp::API_packNodeBones` | `SkinPrep.h::packBonePalette` |
| Defaults: lodDistance 35, lodCell 0.35, drawDistance 0 (off), cullMinAngle 0.002, sortOpaque on, MAX_BATCHES 768, MAX_NODES_BATCHED 512 | `foundation/EngineSettings.h`, `render/RenderAPI.h` | `BatchConfig`, `CullSettings` defaults |

## 3. Architecture (all under `extension/graphics/scene/`, header-only)
| File | Role |
|---|---|
| `SceneTypes.h` | `SceneVertex` (8 floats = legacy GPUVert), `MaterialDesc`, `MeshPartDesc`, `MeshDesc`, `ProxyDesc`, `ProxyHandle` (tag defined here; the shared handle header is untouched) |
| `MeshStore.h` | per-instance CPU store, `MeshHandle` from a `HandleTable` bound to the instance id; validates and COPIES the geometry; computes bounds |
| `SceneStore.h` | retained proxies; `commit()` publishes an immutable `SceneSnapshot` (deep copy, same object if nothing changed) |
| `StaticBatcher.h` | `bakeStaticBatches(snapshot, meshes, cfg, out)` -> `StaticBatchSet` (CPU vertex arrays, bounds, optional LOD copy) |
| `SceneCull.h` | `cullChunks`, `proxyVisible` |
| `SkinPrep.h` | `packBonePalette` |
| `SceneCollector.h` | `collectScene(snapshot, batchSet, meshes, camera, cfg, out)` -> `PreparedScene` (chunk list + dynamic items + palettes), values only |
| `SceneMath.h` | frustum, matrices, bit-level finiteness test |

Dependency boundaries: standard library + `shared/graphics/GfxHandle.h` only. No GL/EGL/Android/JNI, no `IGfxBackend`, no `IGraphicsService`, no FramePlan, no engine header. `shared/graphics` is byte-identical to the Stage 5 tree; `IUiRecorder`, `IGfxBackend`, `core/Batch.*` unchanged. No `.cpp` added to `cpp/`, so `buildA7.sh` compiles nothing new. No process-wide mutable state (the no-global-state guard's probe now instantiates the whole scene layer).

## 4. Contracts and invariants (each tested)
1. **Snapshot semantics.** Everything committed before a collection is in the snapshot; later `update/destroy/setSkinPose` belong to the next one and never change an existing snapshot. A `PreparedScene` stores handles, matrices and indices only (no pointers into stores/snapshots/batch sets): destroying meshes/proxies or re-baking afterwards cannot change or invalidate it. This is the guarantee a later render-graph stage needs for "no pointers into mutable scene storage".
2. **Handles.** Mesh and proxy handles are minted by per-instance tables: stale, foreign-instance and null handles are rejected; a reused slot never revives an old handle. Textures inside a mesh and skins inside a proxy must belong to the same instance.
3. **Untrusted input.** Counts, part ranges (int-overflow safe), material indices, NaN/inf in vertices, bounds, transforms, bone matrices, camera and config values are validated and counted; invalid data is never stored. All finiteness tests are bit-level through a pointer, because buildA7 uses -ffast-math (a Stage 6 device failure).
4. **Determinism.** Proxy order = slot order; chunk order = (cell x, cell z, texture); two bakes of one snapshot are byte-identical.
5. **Accounting.** `cull.seen == frustum + distance + size + visible`; every proxy is counted exactly once (`baked + hidden + staleMesh + culledDynamic + dynamicVisible + overCap == proxies`).
6. A chunk set baked from an OLDER snapshot is not used to exclude proxies from the dynamic list (they are collected as dynamic items rather than silently disappearing).

## 5. Behaviour differences / decisions
- Eligibility for the static bake is an explicit `ProxyDesc` flag set (`visible && isStatic && !noBatch && !skinned`); the host maps the legacy conditions (not a Character, no parent, no attachment) to `isStatic`.
- A bake is a pure function of a snapshot; the legacy "free the CPU copies after baking" is not done (the MeshStore keeps them; the host decides when to destroy a mesh).
- Texture opacity is carried in `MaterialDesc::opaqueTexture` (legacy asked a global `API_isTextureOpaque(tex)`).
- Chunk LOD is the legacy scheme: one distance threshold per chunk, no hysteresis. There is no per-proxy LOD.
- Dynamic proxies are tested with the legacy bounding sphere (AABB scale/translate + 0.2 m; rotation ignored). A rotated long mesh can be culled early or kept late exactly as in the legacy code.

## 6. Not ported / limitations / not verified
- NOT ported: instanced vegetation (`Foliage_*`), shadow-only chunks, shadow-pass chunk selection, depth pre-pass, draw submission, GPU upload. The batch set is CPU data; uploading it is Stage 9 backend work, not wired.
- No spatial index: culling is a linear loop over chunks and proxies (as legacy). No occlusion culling; spheres only (no AABB/OBB test).
- No animation evaluation. `SkinHandle` is an opaque host token that is only checked for instance identity: Stage 7 has no skin resource store, and no code mints `SkinHandle`s yet. Palettes are packed from matrices the host supplies.
- Dynamic items are not sorted, merged or batched; `castsShadow` is carried through unused.
- Not thread-safe (one owner thread). `commit()` copies all proxies when anything changed (O(n)); not measured.
- Not integrated with `FramePlan` or any backend (render-graph work is Stage 8 and was not started).
- The legacy limits (512 proxies, 768 chunks) are configurable defaults.
- Sanitizers: x86-64 glibc only.

## 7. Verification
See CHANGES.md for the exact results. The owner runs `sh tools/validate_gfx_platform.sh --out validation_out_termux` in Termux for Clang/ARM64; the validator now builds and runs `test_stage7_scene`.
