# Stage 5 — CPU-side UI recorder

Status: implemented and verified on GCC 13 / x86-64 (see "Verification"). NOT verified: Clang, Android/NDK, ARM64 (no such toolchain or device was available when this was built).

## Where it lives and what it may depend on
| File | Role |
|---|---|
| `shared/graphics/GfxUi.h` (new) | Backend-neutral layout of one sealed segment: `UiVertex`, `UiCommand`, `UiSegmentPayload`, `uiSegmentWellFormed`. Data structures only. |
| `extension/graphics/ui/UiRecorderPorts.h` (new) | `IUiSegmentSink` (consume one segment synchronously), `IUiTextureResolver`, `UiTexResolve`. |
| `extension/graphics/ui/UiRecorder.h` (new, header-only) | `UiRecorder`: implements `IUiRecorder`; recording, sorting, merging, segmentation, state transitions, accounting. |
| `extension/graphics/ui/ExtensionUiBinding.h` (new) | Connects a recorder to one `GraphicsExtension` (sink = `submitUiSegment`, resolver = `resolveUiTexture`). |
| `extension/graphics/GraphicsExtension.{h,cpp}` | + `resolveUiTexture()` (same handle checks and counters as `renderScene`, pins the object for the frame's plan); `submitUiSegment` now refuses a malformed segment before any backend sees it. |
| `extension/graphics/null/NullBackend.h` | `drawUi` decodes and deep-copies what it consumed (`uiSegments`), validates it (`malformedUiSegments`). Log lines unchanged. |

Dependencies: `shared/graphics` + the C++ standard library. No GL, EGL, Android, JNI, OpenSL, no engine header, no `BackendIdAccess` (rule B5: the recorder only copies and compares opaque `BackendResourceId`s the extension handed it). Header-only on purpose (like `NullBackend`): nothing is added to `cpp/**/*.cpp`, so `buildA7.sh` compiles no new translation unit and the app is unchanged. `IGfxBackend`, `FramePlan`, `IUiRecorder`, `UiSegment` and every other shared contract are UNCHANGED: `drawUi(const UiSegment&)` already carried `data / dataBytes / vertexCount / commandCount / entryState`; Stage 5 only defines what `data` points to.

## Segment contract (what a backend receives)
`segment.data` -> `const UiSegmentPayload*` { `vertices` -> `vertexCount` x `UiVertex` (14 floats, the legacy `Vertex` layout), `commands` -> `commandCount` x `UiCommand` in execution order }. `dataBytes == vertexCount*sizeof(UiVertex) + commandCount*sizeof(UiCommand)`. Commands: `Draw` (a triangle-list range, a `BackendResourceId` texture or null = the backend's white texture, the layer it came from), `SetClip`, `ClearClip`, `SetBlend`. `entryState` is the clip/blend the backend must establish before the first command. **Everything is valid only while `drawUi` runs.** A backend copies what it keeps.

## Behaviour (decisions, each tested)
1. **Capacity** 131,072 vertices per segment (`kUiMaxSegmentVertices`), 131,070 usable by whole quads (a quad is 6). Storage belongs to the recorder instance (design decision U-6: no global buffer), grows lazily up to the capacity and is never written past it.
2. **Overflow**: a command that does not fit seals the pending segment, submits it, and continues in a fresh one. Segment order == submission order == strictly increasing `sequence`.
3. **Sorting**: stable by layer only, per *run* (the draws between two state commands). A layer inversion across a clip/blend change is never reordered, so every draw keeps the state it was recorded under.
4. **Merging**: a draw merges into the previous command when texture handle and layer match and no state command lies between (as `Batch`). Commands are not re-merged after sorting (their vertex ranges would not be contiguous).
5. **Clip/blend** are explicit state commands emitted lazily, right before the first draw that needs them; redundant changes emit nothing; a change with no draw after it emits nothing and is carried by the next draw, possibly in the next segment. Segment *k+1*'s `entryState` is exactly the state segment *k* left the backend in (a refused or empty segment leaves it unchanged). `begin()` resets to no clip / Alpha.
6. **Multiple `drawUi` per pass**: `flush()` seals and submits without ending the session; several `begin()/end()` sessions may share one pass because the sequence counter is not reset by `begin()`. The host calls `resetSequence()` when it opens a pass.
7. **Oversized triangle lists** (`tris` with count > capacity): count % 3 == 0 -> split into whole-triangle pieces (the largest multiple of 3 that fits), the pending segment is sealed first, the last piece stays open for further commands; otherwise REJECTED and counted (`UiReject::Oversized`). Lists that fit are accepted unchanged, including counts that are not a multiple of 3 (as `Batch`; the caller owns that rule).
8. **No out-of-bounds writes**: every write goes through `makeRoom(n)` with `n <= capacity`; checked under ASan with exact-size source buffers. The extension additionally refuses any segment that fails `uiSegmentWellFormed` (bad sizes, null data, draw ranges outside the vertices, bad enum values, negative clips) before the backend is called.
9. **Rejected-command accounting** (`rejectedCommands()` == sum of `stats().rejected[reason]`): recording outside a session, re-entrant calls, null vertex pointer, oversized non-triangle count, negative clip size, invalid blend value, `text()`. `tris(count <= 0)` is a no-op counted as `emptySubmissions`, not a rejection (as `Batch`).
10. **Lifetime**: the recorder owns the storage; the sink consumes the segment synchronously (inline execution, no Deferred); only after `submit()` returns is storage reused (optionally poisoned, for tests). Recording calls made from inside `submit()`/`resolve()` are rejected (`Reentrant`) so storage in flight is never touched. A sink that refuses or throws releases the storage (`segmentsRefused`), recording continues, the sequence number is not consumed.
11. **Textures / pins / ownership**: handles are resolved when a segment is sealed, once per distinct handle per segment. Through the extension, a foreign-instance handle is rejected and counted exactly as in `renderScene` (`crossInstanceRejects`, one invariant violation); stale or not-Ready handles are dropped (`droppedUnresolved`, `rejectedHandles`/`skippedDraws`); the rest of the segment is submitted. Every resolved object is added to the frame's plan references while a frame is open, so `ResourcePins` keep it alive until the plan is consumed (tested with `flushDestroyQueue` while sealed). Context loss during a UI pass was tested with the Stage 4.2 fault script.
12. **Instance ownership**: one recorder per graphics instance, no shared or global state (checked by `run_gfx_no_global_state.sh`, which now also inspects the recorder).

## Deliberate differences from the legacy `Batch` (all listed; none hidden)
| Legacy | UiRecorder |
|---|---|
| `tris(count > MAX_VERTS)` writes out of bounds | split into whole triangles, or rejected + counted |
| recording works any time | requires `begin()` (a session); otherwise rejected + counted |
| no clip/blend; the engine flushes at a change | in-segment state commands; a clip change does NOT seal, so overflow points differ from a legacy host that flushes at each clip change |
| `GLuint` texture names, 0 = white | `TextureHandle` resolved at seal time; null handle = untextured; unresolved = dropped + counted |
| one global buffer | per-recorder storage |
| uploads and draws GL | produces segments only; the backend (later) executes |
| `UiQuad`/`IUiRecorder` has no per-corner colour, mode, radius, triangles | those are on `UiRecorder` itself (`quadEx`, `tris`); see "Finding" below |
Not ported (not required, generated on top of quad/tris later): `radialGradientQuad`, `angularGradientQuad`, `shadowQuad`, `strokeQuad`, `Batch::init/destroy` (shader/GL ownership belongs to the OpenGL backend), the screen-size uniform (the backend gets the viewport from `beginFrame`). `text()` is rejected until stage 6 (fonts, design item D7).

**Finding: `IUiRecorder` cannot express `Batch`.** Its `UiQuad` has one colour and no mode/radius, and it has no triangle submission, so the 22 characterization cases and the parity tests cannot be written against the interface alone. Stage 5 keeps `IUiRecorder` as it is (mapping `UiQuad` -> solid or image mode, `0xRRGGBBAA`) and puts `quadEx`/`tris`/`flush`/`resetSequence`/`globalOffsetX` on the concrete class. Decision for you: extend `IUiRecorder` (a shared-contract change, not a backend change) or keep the concrete-class API until the engine adapter needs it.

## Verification (what was actually run; GCC 13, x86-64 Linux, 1 core)
Source fingerprint (shared/graphics + extension/graphics, the validator's own command): `e2624a131886e778` (the project owner's device may print a different value for the same tree: the Stage 4.7 / 4.7.1 fingerprints could not be reproduced from the zips either, cause unknown).
| Run | Result |
|---|---|
| All 7 earlier graphics suites x 8 configs (plain, ASan, UBSan, TSan, release, a7like, noexc, a7noexc) | PASS, unchanged check counts (113 / 395 / 65 / 66 / 797 / 262 / 1571) |
| `test_stage5_ui_recorder` x 8 configs | 36,866 checks (36,862 without exceptions), 0 failed; includes the 22 ported Batch checks (counted: exactly 22), capacity/overflow, stable sorting, merging, cross-segment order, multiple submissions per pass, clip transitions, oversized lists, rejected-command accounting, segment and resource lifetime, empty/reset behaviour, extension integration, context loss during a UI pass, instance isolation, and 140 x 7 + 3 + 1 randomized runs against an independent reference model |
| `tests/run_ui_parity_matrix.sh` (legacy `core/Batch.cpp` on the recording fake GL vs UiRecorder on a real extension + NullBackend) x 8 configs | 340 checks, 0 failed: 14 scenario comparisons (same cases as the characterization suite), 150 random plain runs, 8 random overflow runs (17 near-full legacy segments in total), 150 random runs with clip/blend |
| Legacy `test_batch_characterization` | 22 checks, 0 failed; `core/Batch.cpp/.h` are byte-identical to the original upload |
| `check_graphics_boundaries.py` (B1-B6) | 285 files, 0 violations |
| `run_gfx_backend_surface.sh`, `run_gfx_id_opacity.sh`, `run_gfx_no_global_state.sh` (now also inspects the recorder) | all OK; `IGfxBackend` unchanged |
| `build_gfx_standalone.sh` (include sandbox, header self-containment, demo with a new step that records UI through the recorder) | OK |
| Undefined symbols of the UI probe object | none of GL/EGL/Android/JNI/OpenSL; only the module's own `GraphicsExtension` methods and libstdc++/libc |
| `validate_gfx_platform.sh` (GFX_QUICK=1, g++ only) | 18 PASS, 0 FAIL, 0 WARN, 3 SKIP; reports `clang` and `ndk` as NOT VERIFIED |
Mutation checks (defects injected into scratch copies, each must fail a suite): overflow seals one quad early, sort key includes texture, unstable sort, merge ignores layer, sorting crosses state commands, split pieces not whole triangles, entry state never advances, sequence not consumed, unresolved texture still drawn, no re-entrancy guard, redundant clip emits a command, begin() keeps state, resolve does not pin, submit skips validation, foreign handle not counted: all detected (one by a crash). One survivor was investigated and fixed in the tests: the drain path's pin check is unreachable while a plan is sealed.

## Not verified / known limitations
- **Clang, Android/NDK, ARM64: not run** (no such toolchain or device here). `tools/validate_gfx_platform.sh` now compiles and runs the Stage 5 suite and the legacy parity test with every compiler it finds; run it in Termux.
- Under `-ffast-math` (buildA7.sh) the 8-bit -> float colour conversion of `UiQuad::rgba` can differ from exact division by 1 ULP; the legacy `Color::rgba` behaves the same. The suite compares with a 1e-6 tolerance. Bit-exact parity uses float colours.
- No real GL: the fake GL records calls, not pixels. Whether a backend applies `SetClip` (scissor origin/flip), blend state and `entryState` correctly is Stage 9's job and is unproven; NullBackend only decodes and validates segments.
- Clip/blend parity with the legacy code is modelled (a host flush per change) and covers runs below one segment; overflow combined with clip/blend is checked against the reference model, not against legacy code.
- The reference model re-implements the documented policy independently; it catches implementation bugs, not a wrong policy decision.
- Performance and memory were not measured: a full recorder holds up to 131,072 x 56 bytes (about 7.3 MB) of vertices plus its command arrays; storage is allocated lazily.
- Resolved UI textures are added to the frame plan's resource list (so the pin mechanism covers them although UI segments execute immediately); this changes `plan.resources` for frames that record UI.
- Unresolvable textures are counted, not reported through `IGraphicsEvents`. The extension does not enforce that `sequence` restarts only at a pass boundary: the host calls `resetSequence()`.
- Non-finite floats pass through unchanged (as in `Batch`); `tris` counts that are not a multiple of 3 are accepted when they fit.
- Thread-safety: one UI/GL thread per recorder, like the extension's frame calls (verified with TSan only for what a single thread plus the watchdog can show).
- Sanitizers: x86-64 glibc only; 32-bit and non-glibc targets uncovered.

## Out of scope (not started)
OpenGL execution, wiring into Alpha Engine screens, text/glyphs/fonts, meshes/materials/skins, scene collection/culling/LOD/render graph, Deferred execution/fences/FramePacer, any change to the legacy `Batch`.

> Stage 6 update: `text()` now works when a text provider (`FontManager`) is attached; see `GraphicsText_6.md`. Without one it is still rejected as described above.
