# Graphics extraction — what is done, what comes next

Last updated: Nov 20, 2026. Companion documents: the three design docs (Phase 1 audit, Phase 2 interface design, Phase 2.1
refinement incl. sections H and I) and `cpp/docs/GraphicsStage1.md` (contracts, lifecycle, GL-thread ownership).

## 1. Goal and rules (unchanged)
Split graphics into: engine code → `shared/graphics` interfaces → `extension/graphics` (CPU-side logic, resource tables, recording)
→ `IGfxBackend` → OpenGL backend (the only code that touches GL). Every mutable graphics table, queue, cache, state and GPU store
belongs to one *graphics instance*. Rules: preserve rendering behavior before optimizing; incremental migration with a working
build after each stage; no big-bang rewrite; engine depends only on `shared/graphics`; no fabricated build/test results; no stage
starts before the previous one is reviewed.

## 2. What is done

| Stage | Result | Verified how |
| --- | --- | --- |
| Design | Phase 1 audit, Phase 2 interfaces, Phase 2.1 refinement; decisions U-1..U-14 and R-1..R-10 recorded (doc sections G, H, I) | Reviewed by you |
| 1 | `cpp/shared/graphics` (64-bit handles `[index:24 gen:20 instance:20]`, HandleTable, types, `IGfxBackend`, `IGraphicsService`, `IUiRecorder` declaration); `cpp/extension/graphics/GraphicsExtension` (tables, lifecycle, request queue, retained-texture budget, staged settings, submission forwarding); `cpp/app/GraphicsComposition` (composition root, not called by `AndroidEntry`); recording `NullBackend` + 113 host checks | Host tests (plain, ASan/UBSan, TSan, `-O2 -DNDEBUG`); **Android build: compiles and links (your report)**. Not exercised at runtime: nothing calls it yet |
| 1 fix | `render/VertexArrays.cpp` used an undeclared `STRIDE` (already in fix55); local constant added | Android build (your report) |
| 2 | Cache writes are atomic (R-10): `io/AtomicFile.{h,cpp}` temp file + rename, used by `ProgramCache`, `SafeShaderCache`, `AssetCache_saveImage`, `AssetCache_saveMesh`; dead `FileSystem::openRawForWrite` removed | 18 host checks incl. 160 concurrent replacements with readers; Android build compiles (your report). **Device behavior not yet checked** — see section 5 |
| 3 | Characterization tests of today's `core/Batch.cpp` against a recording fake GL (`tests/batch`) | 22 host checks (plain + ASan/UBSan). No production code changed |

### Facts the characterization tests pin (the future UI recorder must reproduce them)
- Capacity is `MAX_VERTS = 131072` vertices; whole quads fill 131,070 (21,845 quads). The 21,846th quad flushes *inside the submission call* and issues GL.
- `flush()` per call: one exact-size `glBufferData`, `glUseProgram`, one `glUniform2f`, 7 attribute-pointer setups, then one draw per merged command.
- Adjacent quads with equal texture and layer merge into one draw; different textures in one layer keep submission order.
- Sorting is by layer only (stable) and only inside one flush segment, so a lower layer submitted after a full segment is drawn after it.
- `tris()` with exactly `MAX_VERTS` vertices fits; a larger count flushes then writes past the buffer (unchecked today). R-2: the recorder must split it.

### Code findings that shaped the design
- Font atlas is 512×256 on every device today (`ATLAS_W` is read at static init, before the GL probe).
- `Font::drawText` has five parameters (text, x, y, color, layer); bytes outside 32..127 advance 0.3×size when drawn but are skipped when measured.
- `cpuVerts` is transient (freed after the static bake), so re-baking after context loss needs source data kept, a new persistent cost.
- `buildA7.sh` compiles every `.cpp` under `cpp/`: new `.cpp` files must not reference engine symbols that may not link.
- The module-dependency checker has two baseline violations (`foundation→io`, `loaders→render`) that predate this work.

## 3. Next upgrades (approved extension-first order; details in the design doc, Section J)
Direction (Nov 20, 2026): `extension/graphics` is the main target; the OpenGL backend is an execution layer connected late. Each stage needs your review before the next starts.

| Stage | Scope |
| --- | --- |
| 4 | Complete the GraphicsExtension runtime on NullBackend. **4.1 done (awaiting review):** instance lifecycle and shutdown, frame state machine, misuse diagnostics, boundary checker, callback/locking contract (`GraphicsLifecycleContracts.md`). 4.2 richer NullBackend and fault tests; 4.3 FramePacer and fence contract; 4.4 lock restructure follow-ups; 4.5 thread-affinity checks | **4.6 done (awaiting review):** independent-module contract skeleton: opaque backend ids, FramePlan + arena, host services, NullBackend and instance factory promoted into the module, include-sandbox standalone demo (`tools/build_gfx_standalone.sh`). Architecture: Section K (Claude Doc). 4.2 fault injection/scripted fences and 4.3 FramePacer are not done. **4.6.1 done (awaiting review):** plan resource pins, Failed frame state + recovery, plan-version validation, no process-global state, multi-instance tests; updated roadmap in `GraphicsModuleArchitecture.md`. **4.7 (awaiting review):** identity audit + fixes, platform validator, buildA7 audit; Clang/NDK/Termux/device evidence pending your run of `tools/validate_gfx_platform.sh`. Fault injection (4.2) remains open as a separate step.
| 5 | CPU-side UI recorder in `extension/graphics/ui` (Batch characterization tests are the acceptance contract; old Batch stays until parity) |
| 6 | Extension-side resource management: textures, then fonts, then meshes; no silent legacy GL id reinterpretation |
| 7 | Scene preparation: render-item collection, culling, LOD, grouping, batching preparation, skinning preparation |
| 8 | Render-pass orchestration, one responsibility at a time; backend contract freeze review |
| 9 | Connect the OpenGL backend; legacy renderer stays until parity and device tests |
| 10 | Migrate engine callers to `IGraphicsService`; remove legacy paths and transitional layers |

Independent small tasks: sweep orphaned `*.tmp.*` cache files; the field-by-field `gSettings` table; fix or baseline the two `check_module_deps.py` violations.

## 4. Verification commands
- `sh tests/run_host_tests.sh` runs the graphics, atomic-file and batch tests, then the dependency check (which still reports the two baseline violations).
- Android: `buildA7.sh` (not runnable in the authoring environment).

## 5. Device check for stage 2 (please run once)
1. Delete the app's cache directories (shader binaries, images, meshes), start the app, play briefly, close it.
2. Check the cache directories: files exist, no `*.tmp.*` files remain, and the log shows the "Saved binary / image / mesh" lines.
3. Start the app again: loads should come from cache (no "Write failed" lines, no re-saves).
4. If anything fails, send `engine.log`; the change is limited to the four write functions plus `io/AtomicFile`.

## 6. Not done / limits
- No runtime path uses `GraphicsExtension` yet; stage 1 correctness is established by host tests only.
- Android runtime behavior of the stage 2 cache writes is unverified until section 5 is run.
- `Font::drawText` characterization is not written (needs FreeType and a font file in the test environment).
- Atomic writes are not fsync'd: after a power loss a cache file can still be short; loaders keep validating and deleting bad files.
