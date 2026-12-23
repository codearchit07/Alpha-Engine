# Graphics lifecycle, ownership and locking contracts (Stage 4.1)

Scope: `cpp/shared/graphics`, `cpp/extension/graphics`, `cpp/extension/graphics/GraphicsInstance`, `cpp/extension/graphics/null`, host tests under `tests/graphics`. Nothing here is
wired into the application; the existing renderer is unchanged. Source is the authority; this document describes it.

## 1. Ownership

| Owner | Owns | Must never |
| --- | --- | --- |
| `GraphicsExtension` | Resource tables and metadata, handle validation, request queue, recreation decisions, retained-data policy and budget, staged settings, instance and frame state, diagnostics | Include GL headers, call GL, hold or free a raw GL object. It only holds opaque `BackendResourceId` tokens returned by the backend and never inspects them |
| `IGfxBackend` implementation | Every native GPU object and every GL operation, context attach/loss handling, destruction of native objects, its own cleanup policy for a lost context | Decide which resources exist or must be recreated |
| Platform host (future `GraphicsHost`) | Calling `onSurfaceCreated`, `onContextLost`, `onShutdown(contextCurrent)` on the GL thread; guaranteeing "context current" is true when it says so | Call lifecycle/frame methods from callbacks |
| `extension/graphics/GraphicsInstance` (factory; the engine's composition root in `app/` will call it) | Creating backend + extension, assigning the instance id; the only module allowed to name both concrete classes | Hold resource state |
| Engine code | Calls `IGraphicsService` only | Include `extension/` or `backend/` |

`~GraphicsExtension` and `~GraphicsInstance` issue no backend call. The owner calls `onShutdown(...)` first. Backend teardown (programs, its own
objects) is the backend owner's responsibility; `onShutdown` releases only what the extension asked the backend to create.

## 2. State machines

### 2.1 Instance state (`InstanceState`)
```
                  onSurfaceCreated ok                       onSurfaceCreated ok / onContextLost
   Created ──────────────────────────► Running ◄──────────────────────────────┐ (a context may be absent
     │  ▲                                 │  └─────────────────────────────────┘  or present while Running)
     │  └─ attach fails: stays Created    │
     │ onShutdown                         │ onShutdown
     ▼                                    ▼
   Closed ◄──────────────────────── ShuttingDown   (transient: only callbacks made during onShutdown can observe it)
```
Closed is terminal. After Closed: `createTexture` fails with `InstanceClosed`; every old handle is stale; frame calls are rejected
(`FrameCallAfterShutdown`); `onSurfaceCreated` returns false (`LifecycleAfterShutdown`); `onContextLost`, `abortFrame` and settings setters are
silent no-ops; repeated `onShutdown` is idempotent (counted in `shutdownRepeats`); stats and diagnostics stay readable.

### 2.2 Frame state (`FrameState`) — table in `extension/graphics/FrameState.h`
```
            beginFrame (context attached)
   Idle ───────────────────────────────► FrameOpen ──────beginUi──────► UiOpen
    ▲  ▲                                   │  ▲  │ renderScene (stays)    │  │ submitUiSegment (stays)
    │  │                                   │  │  └────────────────────────┘  │
    │  │ finishFrame                       │  └──────────── endUi ───────────┘
    │  │                                   │ endFrame
    │  └──────────────────────────────── Ended
    │ abortFrame (from FrameOpen, UiOpen, Ended)         every state --onContextLost / onSurfaceCreated / onShutdown--> Idle
```
Every pair (state, operation) not drawn above is rejected: the call returns `false`, changes nothing, calls nothing on the backend, and increments a
counter **in every build** (no assertions). `beginFrame` with no context attached also returns `false` but is *not* a misuse
(`framesSkippedNoContext`). `abortFrame` in Idle is a benign no-op.

### 2.3 Context
`onSurfaceCreated` (every call after the first is a new context, U-10) → extension state is marked Lost first, then `backend.contextLost()`, then
`backend.contextCreated(options, caps)`, then synchronous recreation by policy (index order), then the request queue drains FIFO.
`onContextLost`: state marked Lost, queued native destroys dropped, frame abandoned (no GL), then `backend.contextLost()`.

## 3. Shutdown sequence — `onShutdown(bool contextCurrent)` (GL thread; idempotent)
1. Take `execMtx_`. A call from inside a callback is rejected as `ReentrantCall`.
2. Under `stateMtx_` (no callbacks): count the call; if already Closed → count a repeat and return. Set state `ShuttingDown` (creation now fails).
   `release = contextCurrent && a context is attached` (the flag is not trusted without an attached context); `needLost = !contextCurrent && attached`.
   Collect natives: queued native destroys first (FIFO), then every record in index order. Drop queued creations. Release every record (old handles become
   stale), zero the retained-byte account, drop staged settings, clear caps and the attached flag.
3. Frame state → Idle. Unlocked, backend work only:
   - `release`: if the frame was UiOpen `endPass(Ui)`; if UiOpen or FrameOpen `endFrame()`; then `destroyTexture(native)` for each collected native.
   - `needLost`: `contextLost()` only; **no destruction calls**. The backend follows its own context-loss cleanup policy.
   - neither: no backend call.
4. Under `stateMtx_`: add the released count, publish `Closed`.
Each native is collected once and the records are gone before any backend call, so a repeated or concurrent shutdown cannot destroy anything twice.

## 4. Locking and callback contract

### 4.1 The two mutexes
| Mutex | Guards | Held across external calls? |
| --- | --- | --- |
| `stateMtx_` | texture table, request queue, staged settings, config, caps, counters, misuse ring, instance state writes | **Never.** Not across a backend call, provider, asset source, event listener or the invariant handler |
| `execMtx_` | Serialises GL-thread operations: lifecycle, shutdown, every frame call. Also gives the `onShutdown`/`beginFrame` callers a total order | Yes, across backend calls. Only GL-thread operations take it; resource requests never do, so they are never stalled by a long backend call (this includes `finishFrame`, which may block on the GPU) |

Lock order is always `execMtx_` → `stateMtx_`. Nothing that holds `stateMtx_` ever takes `execMtx_`.

### 4.2 Work that needs a callback: snapshot → execute → commit
1. **Snapshot** under `stateMtx_`: copy the descriptor and take a shared reference to the pixel data (no copy of the pixels).
2. **Execute** with no lock: `IResourceSource::provide/endProvide`, `IAssetSource::loadPixels/endLoad`, `IGfxBackend::createTexture`.
3. **Commit** under `stateMtx_`: re-resolve the handle (generation check). If the resource still exists, publish `Ready`/`Failed`. If it was destroyed
   meanwhile, the new native object is an orphan and is destroyed through the backend afterwards (no lock held). A destroy that arrives while a creation
   is in flight finds `native == 0` and queues nothing; the commit step cleans up.
The queue is swapped out under the lock and processed unlocked; requests made during a drain run at the next drain.
Frame and lifecycle decisions are taken under `stateMtx_`, then the backend is called, then results are committed, preserving the order
(state first, notification after) described in section 2.3.

### 4.3 What a callback may do
Applies to backend methods, providers, asset sources, event listeners and the misuse listener:
- Allowed: `createTexture`, `destroyTexture`, `textureState`, `setExtensionSettings`, `reconfigureBackend`, `stats`, `frameInfo`, `recentMisuse`, `caps`, `setEvents`.
  A texture being created is visible as `Pending`; a destroyed handle is immediately stale.
- Rejected (return false / no-op, counted as `ReentrantCall`, never blocks): `onSurfaceCreated`, `onContextLost`, `onShutdown`, `beginFrame`, `renderScene`,
  `beginUi`, `submitUiSegment`, `endUi`, `endFrame`, `finishFrame`, `abortFrame`. Detected by thread ownership of `execMtx_`.
- Provider contract: a `FromSource` provider (and its data) must stay valid until the texture's destroy has been processed and the next
  `beginFrame`/`onSurfaceCreated` has returned on the GL thread. Providers must not block on another thread that is waiting for the GL thread.
- A callback that makes *another* thread call a lifecycle/frame method and waits for it will deadlock; that is a caller error and is not detected.

### 4.4 Thread contract
| Calls | Thread |
| --- | --- |
| createTexture, destroyTexture, textureState, setExtensionSettings, reconfigureBackend, stats, frameInfo, recentMisuse, caps, setEvents | any thread |
| onSurfaceCreated, onContextLost, onShutdown, beginFrame, renderScene, beginUi, submitUiSegment, endUi, endFrame, finishFrame, abortFrame | the GL thread that owns the backend's context. Calls from two threads are serialised by `execMtx_`, not interleaved |
Thread-affinity assertions are deliberately not part of 4.1.

### 4.5 Known limits (not changed in this stage)
- Lock *granularity* is unchanged: one `stateMtx_` for all tables. Only the callback boundaries were fixed.
- Event listeners fired from GL-thread operations (lifecycle, frame) run while `execMtx_` is held, with no state lock; they must be quick and must not call lifecycle/frame methods. Listeners fired from resource calls on other threads hold no mutex of this extension.
- The default invariant handler still aborts in debug builds for a cross-instance handle (decision U-1); frame misuse never asserts.

## 5. Misuse diagnostics
Every rejected operation increments `GraphicsStats::misuseTotal` and `misuseByKind[kind]`, appends a `MisuseRecord` {instance id, `MisuseKind`, frame state
at the call, frame index, sequence} to a 16-entry ring (`recentMisuse`, oldest first), updates `lastMisuse`, and notifies `IGraphicsEvents::onMisuse` (no lock
held). Kinds: BeginFrameWhileOpen, BeginFrameBeforeFinish, RenderSceneOutsideFrame, RenderSceneWhileUiOpen, BeginUiOutsideFrame, BeginUiWhileUiOpen,
SubmitUiOutsideUi, EndUiOutsideUi, EndFrameOutsideFrame, EndFrameWhileUiOpen, FinishFrameOutsideEnded, FrameCallAfterShutdown, LifecycleAfterShutdown, ReentrantCall.
Counters are per instance; two instances never share them.

## 6. Contract changes relative to Stage 1
- `renderScene`, `beginUi`, `submitUiSegment`, `endUi`, `endFrame`, `finishFrame` now return `bool`. New: `abortFrame`, `frameInfo`, `recentMisuse`, `IGraphicsLifecycle::onShutdown`, `FailReason::InstanceClosed`.
- `beginFrame` after `endFrame` now requires `finishFrame` (or `abortFrame`) first; Stage 1 tests were updated accordingly (113 checks unchanged in number).
- `endFrame` with the UI pass open is rejected instead of closing it silently.

## 7. Boundary checker
`python3 tools/check_graphics_boundaries.py cpp` (self-test: `python3 tests/test_graphics_boundaries.py`). Rules: B1 shared/extension include only std, `shared/graphics`,
(extension) `extension/graphics`, same-directory headers; B2 no GL/EGL symbols in shared/extension; B3 backends never include `extension/`; B4 engine modules never include
`extension/` or `backend/`. Only `app/` may name both; B5 `BackendIdAccess` (minting/reading an opaque backend id) only in backends, `extension/graphics/null/` and `shared/graphics/BackendResourceId.h`.

## 8. Tests
`tests/graphics/test_graphics_stage1.cpp` (113 checks) and `tests/graphics/test_stage4_lifecycle.cpp` (394 checks: transition table, every state × operation on the real extension,
diagnostics, no-context, instance states, shutdown with/without/mid-frame/concurrent, callbacks during shutdown, re-entrancy through backend/provider/listener, orphan cleanup,
concurrent smoke). `NullBackend` gained a `hook` that runs inside every backend method. `tests/graphics/test_stage46_contract.cpp` (65 checks, Stage 4.6: opaque ids, plan seal/execute/release/discard, snapshot, host services, factory). Run all configurations with `sh tests/run_graphics_matrix.sh`; the standalone host build with `sh tools/build_gfx_standalone.sh`.

## 9. Frame plans, host services, opaque ids (Stage 4.6)
**Opaque ids.** `NativeId` (a `uint32_t`) is gone. Backend objects are `BackendResourceId` tokens (null, copy, compare, order). Only a backend can mint or read the raw 64-bit value (`BackendIdAccess`).
**Frame plan.** `endFrame()` seals a `FramePlan` (header + empty pass list in 4.6) in the extension's per-frame `PlanArena`. `finishFrame()` calls `IGfxBackend::execute(plan)` and then `finishFrame()` on the backend; the arena is released when `execute` returns (Inline mode, the only one implemented). Backend call order for a frame is now `beginFrame, [legacy pass calls], endFrame, execute, finishFrame`. A sealed plan that is not executed (abortFrame, onContextLost, onSurfaceCreated, onShutdown) is discarded and counted (`plansDiscarded`); it is never executed later. Counters: `plansSealed/plansConsumed/plansDiscarded`, `planArenaLiveBytes/planArenaPeakBytes`.
**Deferred mode (contract only, not implemented).** The plan will stay alive until the backend confirms it has consumed it on the CPU side. That confirmation is neither GPU completion nor presentation.
**Snapshot.** Viewport and `ExtensionSettings.resolutionScale` are captured at `beginFrame` (after staged settings are applied); changes after that apply to the next frame's plan. A plan holds no pointer into extension tables. Scene-store snapshot rules are specified in `shared/graphics/FramePlan.h` and tested when the scene store exists.
**Host services.** `HostServices{assets, log, platform}` (all optional). Host log and clock calls are host callbacks: never made under `stateMtx_`; re-entering the graphics service from inside one is rejected as `ReentrantCall`. `GraphicsExtension` logs: context created/failed, shutdown, misuse (Warn).
**Declared only.** `shared/graphics/GfxScene.h` (mesh/material/renderable/view descriptions) is a compile-checked POD contract; no interface uses it yet.

## 10. Contract audit of Stage 4.6 (see GraphicsContractAudit_4_6.md)
Changes made by the audit: `PlanGuard` releases the plan on every exit of `execute()` (an `execute()` that throws discards the plan, never retries it); `IGfxBackend::execute` and `GraphicsStats` comments state that "executed" means CPU consumption only; B5 now covers every module; `NullBackend` gained audit hooks (`recycleIds`, `throwInExecute`, `lastPlanAddress`). **The standalone demo proves independent construction and lifecycle execution. It does not prove rendering: plans are empty and nothing is drawn.**

## 11. Stage 4.6.1 hardening
Plan resource pins, `FrameState::Failed` and its recovery, plan-contract version check, per-instance invariant handling and removal of process-global state are specified in `GraphicsModuleArchitecture.md` (C1-C8). New rules for callers: after a throwing `finishFrame()` call `abortFrame()`; `plansExecuted` is now `plansConsumed`; `createGraphicsInstance` needs a host-owned `InstanceIdAllocator`; invariants are read from `GraphicsStats::invariantViolations`.
