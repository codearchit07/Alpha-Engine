# Graphics extraction — Stage 1 (infrastructure only)

Status: implemented and host-tested; Android build not run by the author (see "Verification"). No existing renderer code was changed.

## 1. Directory structure added

```
cpp/shared/graphics/      layer 0, header-only: the only graphics surface engine code may include
    GfxHandle.h           64-bit Handle<Tag>, HandleTable, InstanceIdAllocator
    (GfxDiag.h removed in 4.6.1: invariants are per instance)
    GfxTypes.h            descriptors, policies, Caps, BackendOptions, ExtensionSettings, UiSegment, ...
    IGfxBackend.h         execution interface (implemented by the OpenGL backend in a later stage)
    IGraphicsService.h    engine-facing service + IGraphicsLifecycle (host) + events/stats
    IUiRecorder.h         declaration only (UI recorder is a later stage)
cpp/extension/graphics/   layer 3: GraphicsExtension (tables, lifecycle, queue, budget, staged settings, forwarding)
cpp/extension/graphics/GraphicsInstance.{h,cpp}   instance factory: createGraphicsInstance(); NOT called by AndroidEntry (moved from app/ in Stage 4.6) yet
tests/graphics/           host-only: NullBackend.h (recording backend) + test_graphics_stage1.cpp  (outside cpp/)
```
Dependency rule (enforced by `tools/check_module_deps.py`, modules `shared`=0, `extension`=3): engine code includes only
`shared/graphics`; the extension includes only `shared/graphics`; backends (later) implement `IGfxBackend` and are the only code
that touches GL. The new `.cpp` files include only the C++ standard library and each other, so no engine symbol can be unresolved.

## 2. Handles (U-1)
`[ index:24 | generation:20 | instance:20 ]`, all-zero = null. Resolve order: instance → index range → generation/live.
A slot is retired when its generation would pass 1,048,575. Instance ids come from a process-wide counter that never reuses a
value (limit 1,048,575; creation returns null beyond it). A handle from another instance never resolves; it is counted
(`crossInstanceRejects`) and reported via `reportInvariant` (debug builds abort unless a handler is installed).

## 3. Instance versus EGL context (R-7)
A graphics instance = extension state + backend instance + resource tables/handle namespace + request queue + caches +
recreation bookkeeping. An EGL context is platform-owned and attached to the backend; an instance survives context loss and attaches
to the next context. Instance identity is never derived from a context. Independent windows with independent contexts use
separate instances; sharing one instance across windows is not supported until context sharing, synchronisation, GL-thread
ownership and surface lifecycle are designed and tested.

## 4. Lifecycle and GL-thread ownership
| Operation | Thread | Notes |
| --- | --- | --- |
| createTexture / destroyTexture / textureState / setExtensionSettings / reconfigureBackend / stats / caps / setEvents | any | take the instance mutex; creation and destruction are queued |
| onSurfaceCreated / onContextLost / onShutdown (4.1), beginFrame, abortFrame (4.1), renderScene, beginUi, submitUiSegment, endUi, endFrame, finishFrame | the GL thread that owns the backend's context | all `IGfxBackend` calls happen here |
| IResourceSource::provide / IAssetSource::loadPixels | GL thread (inside recreation or queue drain) | must not call the service |

State machine per texture: `Pending → Ready`; context loss `Ready → Lost`; recreation `Lost → Ready` (policy) or stays `Lost`
(Skip); any creation failure `→ Failed` (terminal until destroyed, reported via `onResourceFailed`).

Context rules:
1. First `onSurfaceCreated` creates the first context. **Every later `onSurfaceCreated` is a new context** (U-10, conservative) even
   without an `onContextLost` first; the extension then calls `backend.contextLost()` itself.
2. `contextLost()` makes **no GL call**; native names are forgotten, never deleted; queued native deletes are dropped.
3. Recreation is synchronous and in index order (U-2): Retained → stored copy, FromSource → provide/create/endProvide, FromAsset →
   `IAssetSource`, Skip → stays Lost. Then the FIFO queue drains. `onContextRecreated` reports epoch, microseconds, counts.
4. `beginFrame` returns false (and makes no backend call) when there is no context.
5. `finishFrame()` runs without the instance mutex so a blocking sync cannot stall resource requests (U-11); the host calls it after
   the SimLock window as today.
6. The context-liveness probe (R-8) is diagnostic only: it may run on the GL thread in diagnostic builds, must not touch a
   non-current context, and its result never reaches this state machine. Not implemented in Stage 1.

## 5. Backend options (R-6)
`BackendOptions` {shaderVariants, shadowFilterTaps, maxTextureSize} are applied at instance creation (`GraphicsConfig`) and re-applied
on every context creation. Runtime changes use `reconfigureBackend()`, staged and applied at the next `beginFrame` (a frame
boundary with a current context). The backend returns what the change invalidated; the extension recreates accordingly:

| Option | Effect on change | Handled by |
| --- | --- | --- |
| shaderVariants | programs rebuilt; textures/meshes untouched | backend (`kEffectPrograms`) |
| shadowFilterTaps | programs rebuilt; textures untouched | backend (`kEffectPrograms`) |
| maxTextureSize | textures recreated; Skip-policy textures become Lost | extension (`kEffectTextures`) |

This table is the contract used by the test NullBackend; the OpenGL backend must report the same effects (to be confirmed at its stage).
`ExtensionSettings` {resolutionScale, maxFramesInFlight} are staged and applied at `beginFrame`. A staged change made while no context
exists is applied at the next context creation. Fields of `gSettings` not named in U-8 are still unclassified.

## 6. UI segmented execution (R-1, R-2) — interface only
The recorder is CPU-side. When a segment would exceed `kUiMaxSegmentVertices` (131,072) it seals the segment, submits it
(`IGraphicsService::submitUiSegment` → `IGfxBackend::drawUi`) and continues in the next; segments execute in `sequence` order
and `UiSegment::entryState` carries clip/blend so ordering and state are preserved. `Batch::quad`/`flush()` never run GL. A command
that cannot be represented is rejected and counted (`IUiRecorder::rejectedCommands`); debug builds identify the submission.
No out-of-bounds write is allowed. Not implemented in Stage 1.

## 7. Known limits of Stage 1 (open for later stages)
- (Stage 4.1) Backend, provider, asset and event callbacks no longer run under the state mutex; see GraphicsLifecycleContracts.md section 4. Lock granularity (one state mutex for all tables) is unchanged.
- Only textures have a resource table; meshes, fonts, skins and materials have handle types only.
- `UiSegment` texture references are not resolved to native ids yet (UI recorder stage).

## 7a. Retained texture budget (U-3) and R-4 / R-5 / R-10 (settled)
- Budget: `GraphicsConfig::retainedTextureBudgetBytes` (default 32 MiB), counting Retained copies only. A Retained request over budget
  returns a null handle with `FailReason::BudgetExceeded`; nothing is silently downgraded or discarded. The caller must choose
  Skip or FromAsset.
- R-4 (decided): a font made off the GL thread is Pending; `text()` on a Pending font uploads it first (as `drawText` does today);
  queued uploads drain at `beginFrame`. Reason: preserves today's behavior without a skipped-text frame.
- R-5 (decided): `RecreatePolicy::fromAsset(path)` exists; over-budget Retained returns Invalid + reason. Reason: U-3 forbids silent loss.
- R-10 (decided, later track): cache writes go to a unique temp file in the destination directory, then rename over the final path;
  loaders keep their header checks and stop deleting on a short read once writes are atomic. Reason: today `fopen(path,"wb")` truncates the
  final file, so a crash or concurrent reader sees a partial file.

## 8. Verification
Host: `sh tests/run_host_tests.sh` (graphics step: 113 checks). Built with `-Wall -Wextra -Werror` and the device flags that apply
on the host (`-fvisibility=hidden -ffast-math`), and run under ASan+UBSan, TSan and `-O2 -DNDEBUG`.
Android: **not built here** (no NDK/clang in this environment). `buildA7.sh` compiles every `.cpp` under `cpp/`; the three new `.cpp`
files reference only std and each other (checked with `nm -u`).

## 9. Stage 2 (cache-write track, R-10)
`io/AtomicFile.{h,cpp}` (POSIX only): temp file in the destination directory (`<path>.tmp.<pid>.<n>`, `O_EXCL`), then `rename` over the final
path; `commit` sets mode 0666 before the rename and, on any failure, deletes the temp and leaves an existing final file untouched.
Used by `ProgramCache::saveBinary`, `SafeShaderCache` binary save, `AssetCache_saveImage` and `AssetCache_saveMesh`. `FileSystem::openRawForWrite`
had no other callers and was removed. Guarantee: atomic against process crash and concurrent readers/writers; no fsync, so after a power loss
a file may still be short or empty and loaders keep validating and deleting files that fail. A crash between open and commit can leave a
`*.tmp.*` file behind (not swept yet). Host test: `tests/test_atomic_file.cpp` (18 checks).

## 10. Stage 4.1
Instance lifecycle, shutdown, the explicit frame state machine, misuse diagnostics, callback/locking rules and the boundary checker are documented in `GraphicsLifecycleContracts.md`.
