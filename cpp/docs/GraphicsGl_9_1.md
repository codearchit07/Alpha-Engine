# Stage 9 part 1 — OpenGL ES backend: lifecycle, textures, geometry (cpp/backend/gl)

> Update (9.2): `drawUi` now draws UI segments; see GraphicsGl_9_2.md. Scene passes are still counted, not drawn.

Decision (owner): option A, a NEW backend implementing `IGfxBackend`; the legacy renderer stays as it is. It lives in `cpp/backend/gl` (architecture check B3: it includes `shared/graphics` and GLES only, never `extension/*`; B5 allows `BackendIdAccess` there). The engine's `buildA7.sh` compiles every `.cpp` under `cpp/`, so `GlesBackend.cpp` is built by the real build and needs the NDK GLES2 header.

## Staging of Stage 9
- 9.1 (this step): context lifecycle, textures, geometry buffers, frame/pass bookkeeping, plan accounting. **No draw calls yet**: `drawUi`, `drawBatch` and `execute` validate and count (`stats().drawRequestsNotDrawn`).
- 9.2: UI segments (shader and state parity with the legacy `core/Batch`, checked against the fake GL call stream). 9.3: scene passes (shadow, opaque, alpha) from FramePlan v3. 9.4: wiring and device run (composition root, not this module).

## Behaviour
- `GlesBackendConfig::present` is called from `finishFrame()` (the host swaps buffers; the backend has no EGL dependency).
- `contextCreated`: reads `GL_MAX_TEXTURE_SIZE` (fails if it is 0 or a GL error is raised), effective limit = min(GL, `opts.maxTextureSize`), `Caps.maxAtlasSize` = min(requested or 512, limit). A second `contextCreated` without `contextLost` forgets the old resources without calling GL (their context is gone). `contextLost` forgets everything without GL calls.
- Backend ids are a private counter, never GL names: a recycled GL name can never alias an old id, and an id from a dead context is "unknown" (counted, no GL call).
- Textures: RGBA8 -> `GL_RGBA`; R8 -> `GL_ALPHA` (the legacy 8-bit text atlas; the UI text shader samples `.a`). Upload with `GL_UNPACK_ALIGNMENT 1`, clamp-to-edge, linear or nearest. Mipmaps only for power-of-two sizes (ES2); otherwise skipped and counted (`mipmapsSkippedNpot`), never a GL error. The block must match the description (size, format) or the create is refused before any GL call.
- Geometry: one `GL_ARRAY_BUFFER` per object, `GL_STATIC_DRAW`, `PosNormalUv8` (32 B/vertex), validated against the description.
- GL hygiene: stale errors are cleared first (counted as `foreignErrorsCleared`), the texture binding, array-buffer binding and unpack alignment are restored, a failed create deletes its name, and no call leaves an error pending.
- `reconfigure` returns the same effect bits as the NullBackend (`kEffectPrograms` when variants/taps change, `kEffectTextures` when the texture limit changes).
- `execute(FramePlan)` checks that every geometry, texture and listed resource of the plan is held by this backend (`planUnknownRefs` must stay 0) and counts draws.

## Tests (tests/gl/test_stage91_gles.cpp, 156 checks, in the 8-config matrix and in the Termux validator)
Against `tests/gl/fakes` (a state-tracking fake GLES2: names per context epoch, bindings, error queue, injected failures, misuse notes): context and limits, upload parameters and data, foreign-state restoration, R8, mipmaps, validation without GL calls, injected GL failures (no leak, no pending error), geometry bytes, destroy kinds and double destroy, context loss (nothing freed in a dead context, ids not reused), frame/pass bookkeeping, plan accounting, the backend under the REAL GraphicsExtension (create, frame, submitPlan, loss and recreation, destroy between submit and seal), and 25 randomized rounds where every GL object must belong to exactly one Ready resource. 12 injected backend defects were each caught; the first test run also exposed a real bug (a failed `glGenTextures` left its error pending), fixed here.

## Not covered
No pixel is drawn yet. The fake GL checks protocol (names, bindings, errors), not driver behaviour; real ES2 drivers, EGL, shader compilation and the NDK build are Stage 9.2-9.4 and your device run.
