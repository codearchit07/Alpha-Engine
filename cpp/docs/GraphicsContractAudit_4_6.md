# Stage 4.6 contract audit (no new functionality)

Scope: the five points requested after the 4.2/4.6 review. Method: read every backend call site, add tests that can fail,
**mutation-check** them (break the extension on purpose and confirm the suite fails), run under ASan/UBSan/TSan.
The demo proves independent module construction and lifecycle execution. It does **not** prove rendering.

## Findings

| # | Point | Result | Evidence |
|---|---|---|---|
| 1 | Plan lifetime (Inline); CPU consumption / GPU completion / presentation separate | **Holds, one defect fixed.** The plan is alive while `execute()` runs (arena live > 0, state Ended, executed = 0) and released and counted before the backend `finishFrame()`; ASan confirms the plan memory is poisoned after `execute` returns. Nothing the backend calls from inside `execute()` can free it (5 re-entrant frame/lifecycle calls rejected, 2 lifecycle calls counted); another thread's `onShutdown` waits for `execute()` to leave. **Defect:** the build has exceptions enabled, and a throwing `execute()` left the plan sealed and re-executable. Fixed with `PlanGuard`. | `test_stage46_audit.cpp` tests 1, 1b, 1c, 5; mutations M2, M3 |
| 2 | Resource destruction cannot invalidate a sealed plan | **Holds today, but only because plans hold no resource ids and native work is confined to frame boundaries.** Every `createTexture/destroyTexture/reconfigure` backend call is made at frame state Idle, never while a plan is sealed (1,500-op stress, resource thread running concurrently, both id modes). | audit test 2/3; mutation M4 |
| 3 | `BackendResourceId` cannot be built or read as a native handle by extension or host | **Holds against accidental use; cannot stop deliberate bit-copying.** 13 compile-failure snippets (integer construct/assign/convert/cast/hash/arith) fail as required, two controls compile. Rule B5 now bans `BackendIdAccess` in every module outside backends and `extension/graphics/null`; the standalone script bans it in the demo. Immediate id recycling (as GL does) breaks nothing. | `tests/run_gfx_id_opacity.sh`, checker (35 self-test checks), audit test 3 |
| 4 | Sealed-but-not-executed plans: context loss, shutdown, abort, surface recreation | **Holds.** Covered: abort; context lost; surface recreation with and without prior loss; staged backend options + recreation; shutdown with live and dead context; instance destroyed without shutdown (no leak under LeakSanitizer); 12 randomized sequences of 4,000 operations each (valid and invalid) with invariants after every op: sealed - executed - discarded = 1 exactly when state is Ended; arena live bytes > 0 exactly then; backend plans = executed counter; no backend violation; executed plans have increasing frame index and the current epoch. | audit tests 4a, 4b; mutation M1 |
| 5 | The demo builds from `shared/graphics`, `extension/graphics` and its own host code only | **Holds, now proven rather than assumed.** Sandbox contains only those directories. `g++ -MM` lists exactly 14 module headers, all inside it; every module header compiles alone; no GL/EGL/Android/JNI/Vulkan include; demo has no `BackendIdAccess`; no `memcpy/reinterpret_cast` in extension sources or demo; engine includes are rejected. Linked libraries: libstdc++, libgcc_s, libc, libm. | `sh tools/build_gfx_standalone.sh` |

## Remaining contract weaknesses (not fixed; need a decision)

1. **"executed" is a misleading name.** `plansConsumed` means "the backend returned from `execute()`". Recommend renaming to `plansConsumed`.
2. **Destruction safety is by timing, not by mechanism.** Plans hold no resource ids yet. When they do (stage 6+), Inline stays safe only while native destruction remains frame-boundary-only; Deferred needs an explicit plan-consumed acknowledgement and a deferred-destruction list. Not designed yet.
3. **Id opacity is a convention at the language level.** A host can still `memcpy` an id; the checkers only catch `BackendIdAccess`. `BackendIdAccess` itself is public. Ids may be recycled by a backend, so equality is not identity over time: the extension must never use an id as a long-lived key after destroying the object (true today).
4. **`IGfxBackend::execute` has a no-op default.** A backend that forgets to override it silently ignores plans. Harmless while plans are empty; recommend making it pure virtual at stage 8.
5. **State after a throwing `execute()`.** The plan is discarded but the frame stays Ended; the host must call `abortFrame()`. A retried `finishFrame()` would present without executing anything. Not guarded.
6. **One plan in flight.** `plan_` is a single slot; `maxFramesInFlight` is not honoured by plans. Deferred mode needs a ring.
7. **No contract-version negotiation.** `FramePlan::contractVersion` is written but never validated by a backend.
8. **Process-global state remains in `shared/graphics`:** `InstanceIdAllocator::processWide()` (default argument) and the invariant-handler slot in `GfxDiag.h`. Neither is Alpha Engine state, but two hosts linking the module into one process share them.
9. **Compiler coverage.** Verified with GCC only (`-Wall -Wextra -Werror -pedantic`, sanitizers). Clang/NDK and `-ffast-math` builds of the new files are untested here; the sandbox script falls back to `c++` and accepts `GFX_WERROR=0`.
10. **Still not exercised:** scene-store snapshot rules (no scene store), Deferred mode, GPU fences, Android build and device run.

## Status after Stage 4.6.1
Resolved: 1 (renamed `plansConsumed`), 2 (explicit pins, `flushDestroyQueue`), 4 (pure `execute`), 5 (`Failed` state), 7 (version check), 8 (process-global state removed).
Partly: 3 (B5 now also in every engine module, still convention against `memcpy`). Open: 6 (single plan slot), 9 (compilers), 10 (scene snapshots, Deferred, fences, Android).
See `GraphicsModuleArchitecture.md`.
