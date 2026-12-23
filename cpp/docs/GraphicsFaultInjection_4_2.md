# Stage 4.2 — NullBackend deterministic fault injection

Scope: `extension/graphics/null/NullBackend.h` and `tests/graphics/test_stage42_faults.cpp`. `IGfxBackend`, `FramePlan`, `GraphicsExtension` and `shared/graphics` are UNCHANGED
in 4.2 (the backend surface guard passes unchanged). Scripted fences are out of scope (stage 8.5).

## API (all per NullBackend object; no globals, no static data)
- `enum class BackendMethod` (every IGfxBackend method incl. the const `planContractVersion`), `enum class FaultKind { Fail, Throw, LoseContext }`.
- `bool addFault(method, nth, kind)` : fail the Nth call (1-based, counted since construction) of `method`. `bool failIn(method, k, kind)` : the k-th call from now.
  Faults are ONE-SHOT. Scheduling is validated; a rejected fault returns false and increments `rejectedFaults` (never silently ignored): nth == 0, nth already in the past,
  duplicate (method, nth), or an unsupported combination (below).
- `fired()` (method, call index, kind, sequence), `pendingFaults()`, `clearFaults()`; every fired fault also logs `fault:<method>#<n>:<kind>` at the moment it fires.
- Counters/threads: `calls(m)`, `totalCalls()`, `firstThread(m)`, `lastThread(m)`, `distinctThreads()`, `calledOnlyFrom(thread)`.
- Budget: `setResourceBudget(maxTextures, maxBytes)` (0 = unlimited), `liveBytes()`, `budgetRejections`; createTexture over budget returns the null id and logs `fault:budget-exhausted`.
- Lost window: `lostUnreported`, `injectedLosses`, `lostWindowCalls`, `lostWindowExecutes`.
- Old ad hoc flags (`failContext`, `failTexture`, `throwInExecute`, `planVersion`, `recycleIds`, `restartIdsPerContext`, `hook`) are kept; existing suites run unchanged.

## Fault semantics
| Kind | Applies to | Effect |
|---|---|---|
| Fail | `contextCreated` (returns false), `createTexture` (returns the null id) | the call reports its own failure value. Void methods have no failure value: rejected. |
| Throw | `execute` only, exceptions enabled | `std::runtime_error`. Execute is the one documented throwing point (PlanGuard). Rejected elsewhere and in `-fno-exceptions` builds. |
| LoseContext | every method except `contextCreated`, `contextLost`, `planContractVersion` | the context dies DURING the call: the call has no effect (returns its neutral value), the backend enters the lost window. |

Lost window: after an injected loss the extension does not know until the host calls `onContextLost()` (as with a real EGL loss). Calls in that window are counted as `lostWindowCalls`,
are not recorded as normal calls, and are NOT contract violations; `execute` in the window records no plan (`lostWindowExecutes`). `contextLost()` / `contextCreated()` end the window.

## Scenario matrix (test_stage42_faults.cpp; every row also asserts violations == 0, no leaked/stale backend objects, arena and pins released, plans sealed == consumed + discarded + failed)
| # | Scenario | Fault | Verified recovery |
|---|---|---|---|
| S1 | script validation | 7 invalid schedules, duplicate, past | all rejected and counted; valid ones pending; `clearFaults` |
| S2 | counters / threads | none | exact per-method counts of one frame; all calls on the GL thread |
| M1-M11 x {prompt, late} | LoseContext at the first call of reconfigure, createTexture, destroyTexture, beginFrame, beginPass, drawBatch, drawUi, endPass, endFrame, execute, finishFrame | one loss mid-frame, host told right after the call (prompt) or at end of frame (late) | fault fired at exactly the requested call; no plan executed in a dead context; context recreated (epoch + 1); retained resource Ready again; next frame's plan executes with every referenced resource alive; staged options re-applied (reconfigure); each case run twice: identical backend log |
| F1 | ContextCreated Fail (first creation, and during recreation after a loss) | Fail | Created/no-context state, frames skipped (not misuse), creates queued; resources stay Lost; retry recreates them all |
| F2 | CreateTexture Fail, Nth realization, normal and during recreation | Fail | exactly that handle Failed + one event; others Ready; `onContextRecreated(recreated, failed)` counts; host destroy + recreate -> Ready; retained bytes accounted |
| F3 | Execute Throw at plan N (exceptions builds) | Throw | Failed state, plan never retried or presented, `beginFrame` refused, `abortFrame` recovers, later plans execute |
| F4 | destroy a texture while its plan is sealed, plan ends 3 ways: consumed / execute throws / context lost in execute | Throw, LoseContext | `flushDestroyQueue` while sealed destroys nothing; destroy runs exactly once after the plan; after a loss the pending destroy is dropped and never issued to a new context |
| B1 | backend budget (textures, bytes) | budget | surplus creations Failed (BackendFailed) + events; freeing + recreating works; bytes budget |
| B2 | extension retained budget | none | `BudgetExceeded` rejection before any backend work; fits again after destroy |
| B3 | budget shrinks between contexts | budget | recreation: first N come back, the rest Failed with events and exact counts |
| L1 | locking | none | a hook that calls `stats()`, `frameInfo()`, `textureState()` inside EVERY backend method (13) completes: the state lock is never held across a backend call |
| T1 | threads | none | 3000 unthrottled resource-thread create/destroy calls: no backend call from any thread but the GL thread; queue drains to 0 |
| I1 | independent instances | faults on A only | B's backend log is identical to a lone fault-free control run; A's faults fired exactly; foreign handles invalid |

## Documented behaviour found by the tests (not changed in 4.2; for review)
1. A `createTexture` that fails because the context died inside the lost window leaves the handle `Failed` for good: the extension cannot tell loss from a real failure, and Failed resources are not recreated on the next context. The host must destroy and recreate it (tested).
2. If the host reports the loss late, a sealed plan executed in the window counts as `plansConsumed` although nothing executed (only NullBackend sees `lostWindowExecutes`).
3. Throwing from any backend method other than `execute` is outside the contract; the script refuses to schedule it.
4. `drainQueue`'s pin check is unreachable while a plan is sealed (beginFrame is not allowed then); `flushDestroyQueue` is the path that honours pins.

## Remaining weaknesses
Clang/ARM64 not yet run for 4.2; the backend is single-threaded by contract and the test only observes thread ids; the budget model counts textures and bytes only (no mipmaps/fragmentation); the lock probe covers the state lock only (execMtx_ is held across backend calls by design);
the 1-core assistant environment cannot exercise real concurrency in T1.
