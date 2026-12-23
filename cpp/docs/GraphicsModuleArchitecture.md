# GraphicsExtension: independent module — architecture and contracts (after Stage 4.6.1)

Governing requirement: the graphics extension is an independent, reusable module. Alpha Engine is one host. The extension decides
what rendering work is needed and prepares it on the CPU; a backend only executes the prepared work.

## 1. Dependency diagram

```
 host application (Alpha Engine adapter, demo, any other app)
   |  implements: IHostAssets / IHostLog / IHostPlatform (optional), owns InstanceIdAllocator
   |  creates:    one GraphicsInstance per graphics stack
   v
 extension/graphics   core, GraphicsInstance factory, PlanArena, ResourcePins   --+--> extension/graphics/null (NullBackend)
   |                                                                              |
   v                                                                              v
 shared/graphics  (headers only, C++17 standard library only)
   handles, descriptions, IGraphicsService, IGfxBackend (14 locked methods), FramePlan, HostServices, BackendResourceId
 backend/gl (stage 9) --> shared/graphics + GLES        engine --> shared/graphics only
```
Enforced by `tools/check_graphics_boundaries.py` (B1 includes, B2 no GL symbols, B3 backends, B4 engine, B5 id access, B6 std-only),
`tests/run_gfx_backend_surface.sh`, `tests/run_gfx_id_opacity.sh`, `tests/run_gfx_no_global_state.sh`, `tools/build_gfx_standalone.sh`.

## 2. Contracts (all verified by tests, see section 5)

**C1 Instances and identity (see GraphicsIdentity.md).** Every mutable byte belongs to one `GraphicsInstance` or to the host. `shared/graphics` and `extension/graphics`
contain no mutable global or function-local static (symbol-table check). `InstanceIdAllocator` is host-owned and has no
process-wide default. Instances sharing an allocator get distinct ids and reject each other's handles; independent hosts partition the id space with
`InstanceIdAllocator(first, last)`. Allocators with overlapping ranges can issue equal ids, so cross-use between them is NOT detectable: a
formally documented limitation pinned by tests. Handle packing masks every field; an instance built with id 0 or above 20 bits is born Closed.
**C2 Invariants.** A violated internal contract is counted per instance (`GraphicsStats::invariantViolations`), logged through that
instance's `IHostLog` (Error), and aborts only if `GraphicsConfig::abortOnInvariant` is set. The old process-wide handler is gone.
**C3 Plans.** `endFrame` seals an immutable `FramePlan` in a per-frame arena; `finishFrame` calls the pure-virtual
`IGfxBackend::execute`; the arena is freed when `execute` leaves, before the backend `finishFrame` (present/sync). "Consumed" =
CPU consumption only; GPU completion and presentation are separate and not yet modelled. Inline only; no Deferred, no fences.
**C4 Plan resources and lifetime tracking.** A plan lists the backend objects it depends on (`resources`, sorted, unique). The
extension pins them from sealing until the plan is consumed, discarded or failed. Native destruction of a pinned object is
deferred (`destroysDeferredByPlan`) and runs only after the pin is gone, through the normal drain or `flushDestroyQueue()` (GL
thread; valid while a plan is sealed; rejected from callbacks). A pin is scoped to one plan lifetime; backend ids are never
identities: they are not stored across plans, textures are identified by handle, and every context gets fresh native objects.
**C5 Failure.** If `execute()` throws, the plan is *failed*: freed, counted (`plansFailed`), frame state `Failed`. In `Failed`
every frame call except `abortFrame()` is rejected (`MisuseKind::FrameFailed`) and reaches the backend not at all, so nothing is
executed again or presented. `abortFrame()` returns to `Idle`; context-lost, surface-created and shutdown also reset it. No
try/catch is used, so the module still builds with `-fno-exceptions`.
**C6 Versioning.** `FramePlan::kContractVersion` (now 2) changes with the layout or meaning. A backend declares its version
(`planContractVersion()`, pure). The factory refuses a mismatching backend (no instance id consumed); an extension built directly
refuses to create a context (`planContractMismatch`); `NullBackend` refuses to execute a foreign plan.
**C7 Backend surface.** `IGfxBackend` is locked to 14 methods and 2 includes; it contains no decision vocabulary. Plans produced by the
extension are identical whatever the backend does with ids, caps and timing (test).
**C8 Host services.** Optional assets/log/clock. Callbacks never run under the extension's state lock; re-entry is rejected.

## 3. Source changes of this stage
Shared: `FramePlan.h` (resources, v2), `IGfxBackend.h` (pure `execute`, `planContractVersion`), `GfxFrame.h` (`Failed`, `FrameFailed`),
`GfxTypes.h` (`abortOnInvariant`), `IGraphicsService.h` (`plansConsumed` rename, new counters), `GfxHandle.h` (no `processWide`),
`GfxDiag.h` removed. Extension: `ResourcePins.h` (new), `GraphicsExtension.{h,cpp}` (pins, `PlanGuard`, `Failed`, version check,
per-instance invariants, `flushDestroyQueue`), `FrameState.h` (Failed row), `GraphicsInstance.{h,cpp}` (version check, id allocator
required), `null/NullBackend.h` (version, id recycling/restart, resource-alive check). Tools/tests/demo: see CHANGES.md.

## 4. Roadmap (updated after Stage 4.7)
| Step | Content | Status |
|---|---|---|
| 4.1 / 4.6 / audit / 4.6.1 | lifecycle, plans, audit, hardening | done |
| **4.7** | **Platform validation and contract review**: identity audit and fixes, validator, buildA7 audit, dependency review | **tooling and GCC evidence done; Clang/NDK/Termux/device evidence needs your run** |
| gate | You run `tools/validate_gfx_platform.sh` in Termux and return the report | passed for 4.7.1 (27 PASS / 0 FAIL / 0 WARN / 2 SKIP, see validation_termux_aarch64_4_7_1.md) |
| 4.2 | NullBackend fault injection (see section 4a and GraphicsFaultInjection_4_2.md) | **done on GCC/x86-64, awaiting review and your Termux run** |
| 5 | UI recorder (Batch parity) — see GraphicsUiRecorder_5.md | **done on GCC/x86-64, awaiting review and your Termux run (Clang/ARM64 not run)** |
| 6 | Resources: meshes, materials, skins, fonts; plan references via the pin mechanism | open |
| 7 | Scene store, collector, culling, LOD, batching, skin prep: one subsystem per step, snapshot tests | open |
| 8 | Render graph + planners; plans carry real passes | open |
| 8.5 | Deferred execution, consumption acknowledgement, fences, FramePacer (design review first) | open, NOT started |
| 9 | OpenGL backend executes `FramePlan`; legacy pass calls leave `IGfxBackend`; real Android build + device validation of the engine | open |
| 10 | Engine migration through the adapter; legacy renderer removed | open |

### 4a. NullBackend fault-injection work (Stage 4.2, implemented; design record, see GraphicsFaultInjection_4_2.md)
Exists today (ad hoc flags): `failTexture`, `throwInExecute`, `planVersion`, `recycleIds`, `restartIdsPerContext`, a per-call `hook`, `caps`.
Missing, to be designed and reviewed as one step: (1) a deterministic fault script ("fail the Nth call of method M", "lose the context during call N",
"throw at plan N"); (2) failure of every backend entry point, not only texture creation and `execute` (contextCreated, reconfigure, begin/end frame, passes,
draw calls); (3) context loss injected in the middle of a frame; (4) per-method call counters and thread-id recording; (5) resource-budget exhaustion; (6) one test per
extension recovery path driven by the script; (7) the scripted-fence part of the original 4.2 stays OUT until the fence contract exists (stage 8.5).

## 5. Tests
`test_graphics_stage1` (113), `test_stage4_lifecycle` (395), `test_stage46_contract` (65), `test_stage46_audit` (66/67 under ASan),
`test_stage461_hardening` (797), `test_stage47_identity` (262), `test_stage42_faults` (1571, fewer without exceptions): plain, ASan, UBSan, TSan, release, buildA7-like, no-exceptions, buildA7+no-exceptions. Scripts: boundaries (41 self-test checks), id opacity,
no global state, backend surface, standalone sandbox build.
