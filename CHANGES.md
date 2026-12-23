# Stage 9.4h: sky probe results and sky draw-order policy (Dec 2 2026)

- Device result (engine_2e7aa9.log, Mali-G57, GPU timer queries, 6 conditions, sun off; GPU ms / fps; cost vs off): off 9.85 / 60.0; full (dome after the opaque scene) 17.01 / 51.8 = +7.17; last (after the glass) 17.11 / 51.8 = +7.26; quad (2 triangles, same fragments as the dome) 16.86 / 53.0 = +7.02; first (dome BEFORE the opaque scene) 12.38 / 60.0 = +2.53; tiny (one small triangle in the empty sky) 9.80 / 60.0 = -0.05. Window pairs agree closely (e.g. full 17.15 and 16.88, first 12.28 and 12.47).
- Reading: geometry is irrelevant (quad = dome); order is not: drawing the sky before the opaque scene saves about 4.6 ms and keeps 60 fps. Every expensive condition has sky fragments that land on pixels the opaque scene already covers (they fail the depth test); in `first` and `tiny` every sky fragment passes. That is consistent with the data but not proven: the next probes would be a tiny triangle over the ground (all fragments fail the depth test) and a large triangle inside the empty sky (all pass). The mechanism on the GPU is still unknown.
- Correction to the stage 9.4g note: I estimated that the earlier "quarter" condition reached only a thin strip of sky. That was wrong: the scaled dome covers the central quarter of the screen (25% of the pixels, most of them over the ground), so quarter ~ full is "a quarter of the rasterized area costs the same as all of it", not "a tiny sky area costs the same".
- Policy for the engine adapter: the Sky pass position is the host's choice (plan order). Recommended default on this device: Sky BEFORE the opaque Scene pass (Shadow, Sky, Scene opaque, Scene alpha), made a setting so another GPU can use the classic order (sky after the opaque scene saves overdraw where early-Z is cheap). Not yet measured in the real game scene or on any other GPU. The legacy renderer draws the sky after the opaque scene; moving that call before the opaque draws is the same experiment there (unverified).

# Stage 9.4g: sky probes (Dec 1 2026)

- Device result with GPU timer queries (engine_8a21db.log, Mali-G57, no glFinish in the windows): GPU execution time off 9.53 ms, quarter 16.53, full 16.64 (sun off); fps 59.7 / 55.0 / 54.3; frame time p95 about 33 ms with the sky vs 20 ms without. So the sky cost is REAL GPU time (+7.1 ms, fps -5.4), not a glFinish artifact. It is independent of the covered area: with the quarter scaling the dome only reaches a thin strip of the sky region above the horizon in this view (my estimate from the screenshot), and still costs the same. With the sky the GPU time sits at ~16.5 ms (min 16.0, max 17.7), about one 60 Hz period; the mechanism is not known. Which shader was active (original or the `const` experiment) is not recorded in the log; both cost about 7 ms.
- Demo A/B: six conditions in twelve 3 s windows (about 39 s: off,full,first,tiny,last,quad,quad,last,tiny,first,full,off): off = no Sky pass; full = the dome after the opaque scene (normal); first = the dome BEFORE the opaque scene (plan order Shadow, Sky, Scene, Scene); tiny = one small clip-space triangle (about 0.5% of the screen) after the opaque scene; last = the dome after the blended glass; quad = a 2-triangle far-plane quad (same fragments as the dome, 2 triangles instead of 1296). The clip-space probes use an identity view-projection (the legacy sky vertex shader puts them on the far plane). Log: per window `gfxab: window=N sky=.. frames fps frameMs | gpuMs`, then `RESULT` (per condition) and `RESULT cost vs off` (gpuMs, frameMs, fps per condition). The demo no longer builds the dome mesh every frame.
- Test: demo test 20170 checks (fake timer extension; per-window means; draw order/index, vertex count, depth state and the uVP identity per condition).

# Stage 9.4f: sky A/B with GPU timer queries instead of glFinish samples (Dec 1 2026)

- Device result (fill-vs-pass A/B, Mali-G57, constant-colour sky shader): drain mean off 9.30 / clip 9.45 / quarter 16.89 / full 16.36 ms. A Sky pass with its draw and program but zero fragments costs +0.15 ms (pass, draw, program switch and state are NOT the cost); the cost appears only when the sky produces fragments, and a quarter of the area costs as much as the full area (quarter/full = 1.075), so it is not proportional to pixels either.
- Re-reading the per-second `gfxperf:` lines: after the A/B, with the sky on (glFinish only once a second), `fps` stays 60.0 while the drain sample reads ~15.5 ms; inside the A/B windows with the sky on `fps` dropped to 52-58. Unverified reading: the glFinish sample taken every 6th frame inside the windows (and the vsync-paced drain itself) distorts the picture, so the "+7 ms" may overstate the real GPU cost.
- Demo A/B redone without glFinish in the windows: three conditions off / quarter / full (order off,quarter,full,full,quarter,off, about 27 s), measuring per window (a) the GPU execution time of every frame with GL_EXT_disjoint_timer_query time-elapsed queries (8 query slots, results collected a few frames later without waiting, disjoint results discarded; functions resolved through eglGetProcAddress via dlopen("libEGL.so"), never linked) and (b) the wall-clock time between frames (fps). Log: `gfxdemo: gpu timer queries available|unavailable`, `gfxab: window=N sky=.. frames=.. fps=.. frameMs mean/median/p95 | gpuMs n/mean/median/min/max`, and two `gfxab: RESULT` lines (per condition, then the sky cost full-off and quarter-off in gpuMs and frameMs/fps). Without the extension the windows still report fps and frameMs.
- `gfxdemo::setGlProcResolver()` test hook. The fake GLES answers GL_GPU_DISJOINT_EXT; the demo test (10613 checks) uses a fake timer extension whose results arrive 3 frames late and checks per-window means and the full-off / quarter-off deltas.

# Stage 9.4e: sky A/B separates fill from pass overhead (Nov 30 2026)

- Device facts (const-variant run): GPU Mali-G57 (ARM, GLES 3.2 driver), surface 1640x720, depthBits 24, mediump fp16 (range 15, precision 10), highp fp32. With the CONSTANT-colour sky shader the sky pass still costs +6.67 ms/frame (nosun-off; off 9.61 ms, nosun 16.28 ms), the sun cost vanished (+0.10 ms, as expected). The real shader measured +7.5 ms earlier, so the shader's trig + texture fetch explain only about 1 ms of it: the cost is NOT the shader. A constant-colour fill of the visible sky area should be a small fraction of a millisecond on this GPU, so something else is expensive (fill/bandwidth setup, per-pass overhead, a render-pass split, DVFS pacing: not yet known).
- Demo A/B reworked (the sun is already measured): eight 4 s windows, four conditions, order off,clip,quarter,full,full,quarter,clip,off (about 35 s): off = no Sky pass; clip = the Sky pass, draw and program are present but every dome triangle is degenerate (no fragments; `Scene::skyScale` = 0 scales the sky's clip-space x,y); quarter = the dome covers a quarter of the screen area (scale 0.5); full = normal. The sun is off inside the windows. RESULT lines: the four means/medians, then `pass+draw cost without fragments (clip-off)`, `fragments (full-clip)`, `quarter area (quarter-clip)`, `quarter/full fill ratio` and `total (full-off)`.
- GPU info line gains `samples=` (MSAA sample count of the surface).
- Test: demo test 5737 -> 9385 checks; the fake GLES answers GL_SAMPLES.

# Stage 9.4d: sky cost investigation tools (Nov 30 2026)

- Device result (3-condition A/B): drain mean off 9.47 / nosun 16.99 / sun 18.08 ms => the sky pass costs ~7.5 ms/frame, the procedural sun only ~1.1 ms.
- Demo: `gfxdemo: gl renderer=... vendor=... version=... depthBits=.. surface=WxH fragMediump(range, precision) fragHighp(range, precision)` logged once per context (with the first frame). The fake GLES gained GL_RENDERER/GL_VENDOR strings, GL_DEPTH_BITS and glGetShaderPrecisionFormat.
- Experiments (not part of the module): `tools/sky_experiment.sh apply|restore|status` with variants `tools/sky_experiments/{approx,notex,const}.frag` (polynomial atan2/asin; trig without the texture fetch; constant colour). They swap `assets/shaders/sky.frag` and regenerate `GlesSceneShaders.h`; `restore` puts the original back. Procedure and how to read the numbers: `docs/GfxSkyExperiments.md`. Variants were checked for: script flow (apply/status/restore round trip leaves the header byte-identical), program build in the fake GLES (39 sky checks pass with each), approximation error (fp32). Not checked: GLSL compilation on a real driver.

# Stage 9.4b: sky A/B measurement in the demo, optional scene utilities isolated (Nov 30 2026)

- Demo: built-in sky A/B (default on, `gfxdemo::setSkyAb(false)` disables), THREE conditions (first device run: sky off 9.56 ms vs on 17.63 ms drain, so the sky costs ~8 ms/frame; the run stopped before the result line, and the demo's sky has the procedural sun on, which the legacy default does not): after 3 s of warmup six 4 s windows with conditions off (no Sky pass), nosun (sky without the procedural sun, the legacy default), sun (with disc + glow) in the order off,nosun,sun,sun,nosun,off (the first 0.5 s of each window is ignored), one glFinish drain sample every 6th frame. Log: `gfxab: window=N sky=off|nosun|sun samples=.. drainMs mean/median/min/max`, then two `gfxab: RESULT` lines (the three means, then base sky cost nosun-off, procedural sun cost sun-nosun, total sun-off). Needs ~27 s of runtime. Afterwards the sky stays on with the sun. `shutdown()` resets the demo clock and the A/B state.
- Isolation (decision D10a): `extension/graphics/scene/` and `extension/graphics/render/` are an optional reference utility. New boundary rule B7 (tools/check_graphics_boundaries.py): nothing outside those directories may include them (core extension, backends, app/, engine modules/GfxAdapter) and they may include only std, shared/graphics, each other and the core-owned `extension/graphics/FiniteBits.h`. `GraphicsExtension.cpp` used `scene/SceneMath.h` only for the finite-bit test; that helper moved to `extension/graphics/FiniteBits.h` (`scene::allFinite` forwards to it). READMEs in both directories, `docs/GraphicsOptionalPlanner.md`. Nothing deleted.
- Tests: demo test 939 -> 5735 checks (A/B windows and conditions, log lines, pass counts and sky uniforms per window, A/B off); boundary self-test 57 checks (8 new B7 cases).

# Stage 9.4: Sky as a regular pass, FramePlan v7 (Nov 29 2026)

- Contract v7 (additive): `PassKind::Sky` (appended after Ui, older values unchanged) and `SceneEnv::sky` (`SkyEnv`: `viewProj`, `haze`, `sunSize`, `sunGlow`; plain values only). A Sky pass is an ordinary list of `DrawCmd`s: the host supplies the dome as a geometry handle and the equirect sky as a texture handle; sun direction/colour and fog colour come from the existing `SceneEnv` fields. No legacy type, no engine global reaches the backend.
- Extension (`submitPlan`): a Sky pass needs the env when it has draws, `cascade` 0, at most one per submission. Env checks: sky values finite, `haze` 0..1, `sunSize` -1..1, `sunGlow` >= 0. A sky draw carries no flags, no model matrix, no alpha cut (violations drop that draw, counted in `drawsDroppedData`). The pass sits wherever the host places it in the plan: Scene (opaque) -> Sky -> Scene (alpha) is the order that lets blended draws lie over the sky.
- Backend (`GlesBackend`): `runSkyPass` with its own program (legacy `sky.vert/sky.frag`, verbatim in `GlesSceneShaders.h`, generator and parity check extended to the `sky` programs). State as legacy: LEQUAL, no depth write, no culling, no blend; depth is cleared once per plan like a Scene pass; end state = a Scene pass's. New stats: `skyPassesDrawn`, `skyDrawCalls`, `skyVerticesDrawn`, `skySkippedNoEnv/NoProgram/Resource`. `ensureSceneWhite()` factored out of `runScenePass` (no behaviour change). NullBackend validates and records Sky passes.
- Demo: the sky is drawn between the opaque scene and the blended glass (14 draws per frame now: 6 shadow, 5 opaque/alpha-tested, 1 sky, 2 glass). `gfxdemo:` log line gains `skyPasses` and `sky(res prog env)`; `gfxperf:` gains `sky=` in the draw-call split.
- Tests: tests/graphics/test_stage94_sky.cpp (131 checks, env/pass/draw rules, NullBackend), tests/gl/test_stage94_sky_gl.cpp (39 checks, fake GLES), demo test 879 -> 939 checks; contract version pins updated 6 -> 7 (stage 9.1, 9.3a).
- Not in this stage: the scene collector/planner (`renderScene`) does not produce Sky passes yet (`PipelineKind::Sky` renderables); the submitPlan path is the one a host uses today. Lines/debug, particles, PostFX and instanced foliage are the next passes.

# Demo log fix (Nov 29 2026)

- cpp/app/GfxDemo.cpp: the demo's log lines (`gfxdemo:`, `gfxperf:`) used LOGI, which the engine compiles out, so nothing was ever written. They use LOGW now (file `files/logs/engine.log`). tests/gl/test_gfx_demo.cpp expects the `W` prefix. No module or contract change.

# Demo performance log (Nov 28 2026)

- cpp/app/GfxDemo.cpp logs a second line once a second, `gfxperf:` (fps from the engine's frame time, CPU ms per frame avg/max with plan and execute split, one glFinish GPU-drain sample per second, draw calls per frame). Fake GLES gets glFinish. tests/gl/test_gfx_demo.cpp parses the line and checks fps = 30 for dt = 1/30, 13 draw calls/frame, >= 2 glFinish samples (879 checks); `GFX_DEMO_TEST_PRINT=1` prints the demo's log lines when running that test on the host.
- No module/contract change. Docs: GfxVisualDemo.md, section "Performance line".

# Fixes after the second device run of the visual demo (Nov 28 2026)

- Textures: new `TextureDesc::wrapRepeat` (default false). The backend sets GL_REPEAT for power-of-two textures that ask for it (non power-of-two: clamp, counted in stats().repeatSkippedNpot; the fake GLES now flags REPEAT on NPOT as incomplete). Cause of the flat ground: every texture was clamp-to-edge.
- Shader (assets/shaders/scene.frag, 2 lines): `uniform float uAlphaOut` and `gl_FragColor = vec4(applyFog(lit), mix(1.0, c.a, uAlphaOut))`. Unset = 0 = alpha 1.0 as before, so the legacy renderer is unaffected. GlesSceneShaders.h regenerated (parity guard OK).
- Backend: alpha-phase draws set uAlphaOut = 1, blend with glBlendFuncSeparate(SRC_ALPHA, ONE_MINUS_SRC_ALPHA, ZERO, ONE), and always use the full program. Fake GLES: glBlendFuncSeparate recorded.
- Demo: ground checker repeats, shadow bias 0 (owner request, to test the gap), glass is translucent now.
- Tests: test_stage93b_scene 140 checks (+9: alpha output, destination alpha, alpha phase with variants, texture wrap), test_gfx_demo 874 (+36). Four deliberate breakages caught.

# Fix after the first device run of the visual demo (Nov 28 2026)

- BUG (backend, 9.3b): the viewport was not restored after a shadow pass, so the scene pass drew into the last shadow map's size (512 x 512 at the bottom-left, squashed) instead of the host viewport. GlesBackend::runShadowPass now restores the host viewport; test_stage93b_scene and test_gfx_demo check the viewport at scene-draw time (the old checks only looked after execute() had finished). Mutation: removing the restore fails them.
- Demo values: lighting now uses the legacy LightSystem.h defaults (sun colour, ambient x 0.85, exposure, fog colour/density), darker checker albedo (the ground was white).
- Known limitation documented: the legacy scene shader writes alpha 1.0, so the alpha phase cannot make the glass translucent (see GfxVisualDemo.md).

# Visual demo of the graphics module (Nov 28 2026)

- New: cpp/app/GfxDemoScene.h (GL-free scene: ground, spinning box, skinned two-bone column, alpha-tested leaf, translucent glass, 3 shadow cascades, fog, orbit camera), cpp/app/GfxDemo.h/.cpp (GL glue, empty unless -DALPHA_GFX_DEMO), hooks in cpp/app/AndroidEntry.cpp (4 #ifdef ALPHA_GFX_DEMO blocks), cpp/buildA7.sh: `GFXDEMO=1 ./buildA7.sh` builds the demo instead of the game. A normal build contains none of it.
- tests: tests/gl/test_gfx_demo.cpp (838 checks) runs the demo scene + glue on the fake GLES; tests/gl/stubs/foundation/Log.h stands in for the engine log; fake GLES gets glClearColor; matrix (8 configs) and validator (gl-demo) register it.
- Docs: cpp/docs/GfxVisualDemo.md (what you should see, the log line, limits). No shared contract change.

# Stage 9 part 3c: GPU-skinned draws, contract v6 (Nov 27 2026)

- shared/graphics: GeometryLayout::PosNormalUv8Skin8 (64-byte skin vertex), kMaxBoneVecs = 216, FramePlan v5 -> v6. A kMatSkinned draw needs the skin layout and a palette of whole bones (<= 216 vec4); the extension drops violating draws, NullBackend counts a violation.
- cpp/backend/gl: skinned draws in scene and shadow passes (uSkinned, uBones slice, aJoints/aWeights, stride 64; always the full program). GPUs that cannot link the 216-vector bone array get it shrunk to 3 (legacy rule) and skip skinned draws, counted. New stats: sceneSkinnedDrawn, shadowSkinnedDrawn, sceneSkippedPalette, sceneSkippedSkinUnavailable.
- tests: new tests/gl/test_stage93c_skin.cpp (92 checks); test_stage93a_env +10; test_stage82b_submit / test_stage8_render use skin geometry; fake GLES gets glUniform4fv and a vertex uniform limit; matrix + validator register the suite (gl-skin).
- Docs: cpp/docs/GraphicsScene_9_3c.md.

# Stage 9 part 3b: GL backend draws Shadow and Scene passes, contract v5 (Nov 27 2026)

- Owner: approved v5 (DrawCmd::alphaCut, ShadowEnv::pcfRadius); shaders from assets/shaders.
- shared/graphics: FramePlan v4 -> v5. Extension validates alphaCut (bad value drops the draw) and pcfRadius; NullBackend records alphaCut.
- cpp/backend/gl: GlesBackend::execute renders unskinned Shadow and Scene passes with the legacy 3D shaders (GlesSceneShaders.h, generated by tools/gen_gl_scene_shaders.py, guarded by tools/check_gl_scene_shader_parity.py). Cascade targets (depth texture + FBO), per-plan environment uniforms, per-draw uMVP/uModel/alpha cut/texture, variants (static/foliage/full), opaque and alpha phase state, host framebuffer/viewport restored. Skinned draws are counted and skipped (9.3c). The alpha phase blend state is this backend's decision (legacy has none). pcfRadius is a no-op with the current shaders (no such uniform).
- tests: new tests/gl/test_stage93b_scene.cpp (129 checks); fake GLES extended (FBO, depth, uniforms, per-unit textures, state recording); test_stage91/93a updated for v5 and the scene white texture; matrix + validator register the new suite and the scene shader parity step (GFX_SHADER_DIR).
- Docs: cpp/docs/GraphicsScene_9_3b.md.

# Stage 9 part 3a: FramePlan v4, scene environment + shadow cascades (Nov 27 2026)

- Owner: "go with your proposal" to GraphicsScene_9_3_Design.md (D-1..D-7); shader folder assets/shaders. 9.3 is split: 9.3a contract (this), 9.3b GL unskinned + shadows, 9.3c skinning.
- shared/graphics: FramePlan v3 -> v4 (SceneEnv, ShadowEnv, PassPlan::cascade, FramePlan::hasEnv/env), PlanSubmission::env, SubmittedPass::cascade. Extension validates the env and cascade rules in submitPlan and seals the env into the plan. NullBackend records env + passLog and flags rule violations. LoweredPlan can carry an env.
- NO GL, shaders or shadow targets in this stage. Scene and shadow draws now REQUIRE an env: callers of submitPlan must supply one (tests updated).
- New: tests/graphics/test_stage93a_env.cpp (254 checks). Changed: test_stage82b_submit, test_stage8_render, test_stage91_gles, tests/run_graphics_matrix.sh, tools/validate_gfx_platform.sh.
- Docs: cpp/docs/GraphicsScene_9_3a.md.

# Stage 9 part 2: GL backend draws UI segments (Nov 26 2026)

- Owner: "if okay, move next" after his Termux run of 9.1 (52 PASS / 0 FAIL / 0 WARN / 2 SKIP, fingerprint a3bccd5015b9d6e1).
- GlesBackend::drawUi renders UiSegments with the legacy UI shaders (new cpp/backend/gl/GlesUiShaders.h, verbatim from core/Batch.cpp); program/vertex buffer/white texture built at contextCreated (failure disables the UI only), per-segment state, GL-origin clip conversion, blend modes, defined end state. Scene passes still NOT drawn (9.3).
- New: tools/check_gl_shader_parity.py (shader text must equal core/Batch.cpp; validator step gl.shader-parity), tests/gl/test_stage92_ui.cpp (194 checks, end-to-end recorder -> NullBackend vs GlesBackend stream comparison), fake GLES2 extended (shaders, programs, attributes, uniforms, draw state and draw-time validation).
- Changed: tests/gl/test_stage91_gles.cpp (counts exclude the backend's own UI objects), tests/run_graphics_matrix.sh and tools/validate_gfx_platform.sh (gl-ui step, shader-parity step).
- Docs: cpp/docs/GraphicsGl_9_2.md.
- Verified (GCC 13 x86-64): see the delivery message. NOT verified: Clang, NDK, ARM64, a real GL driver (shaders never compiled by a driver here).

# Stage 9 part 1: OpenGL ES backend, lifecycle + textures + geometry (Nov 25 2026)

- Owner decision: option A, a NEW backend (the legacy renderer is untouched). New directory cpp/backend/gl (GlesBackend.h/.cpp; includes shared/graphics and <GLES2/gl2.h> only). Built by buildA7.sh like any cpp/ source.
- 9.1 scope: context lifecycle, textures (RGBA8 -> GL_RGBA, R8 -> GL_ALPHA, ES2-safe mipmaps), geometry buffers, frame/pass bookkeeping, plan accounting. NO draw calls yet: drawUi/drawBatch/execute validate and count (stats().drawRequestsNotDrawn). UI drawing is 9.2, scene passes 9.3.
- Tests: tests/gl/test_stage91_gles.cpp (156 checks) + a state-tracking fake GLES2 in tests/gl/fakes; registered in tests/run_graphics_matrix.sh (8 configs) and as a new gl-backend step in tools/validate_gfx_platform.sh (the fingerprint now covers cpp/backend too).
- A bug found by the new tests and fixed in the same step: a failed glGenTextures/glGenBuffers left its GL error pending.
- Verified (GCC 13 x86-64): 8/8 matrix configs for the new suite, validator 52 PASS / 0 FAIL / 3 SKIP (no clang, NDK, sanitizer flag on this machine), boundary checks (44 files, 0 violations). NOT verified: Clang, NDK, ARM64, a real GL driver.
- Docs: cpp/docs/GraphicsGl_9_1.md.

# Stage 8.2b fix after the owner's Termux run (Nov 25 2026): 49 PASS / 1 FAIL / 0 WARN / 2 SKIP

- FAIL was clang.standalone: build_gfx_standalone.sh refuses `memcpy` in GraphicsExtension.cpp (raw-reinterpretation scan) and my new finite test used it. Fixed: GraphicsExtension.cpp now calls scene::allFinite (SceneMath.h, the bit test already used by the scene code). No behaviour change; standalone script passes again.
- Overlay fix: examples/gfx_host_demo/main.cpp (needed by the standalone check) was missing from my slim overlay; it is included now.
- Device result worth knowing: all 13 suites pass on Clang/aarch64 (stage82b 1,608, stage8_render 770, stage82 130,716). test_stage7_scene shows 6062 checks vs 6106 on x86; the whole 44 difference is the cull section (1549 vs 1593: the randomized ordering loops add one check per visible chunk). All its equality checks pass (diffs == 0 against the legacy frustum code). Cause of the count difference not established; an x86 FMA-contraction experiment did NOT reproduce it.

# Stage 8 part 2b: plan submission, FramePlan v3, lowering (Nov 25 2026)

- Owner decision: "go" after his Termux run of 8.2a (47 PASS / 0 FAIL / 2 SKIP). Also: project trimmed to the graphics-only overlay (see below).
- Contract change (shared/graphics): FramePlan v3 (DrawCmd with geometry, MaterialKey, firstVertex/vertexCount, model/palette indices; FramePlan transforms + palette), new GfxPlanSubmit.h, IGraphicsService::submitPlan and stats (submitsAccepted/Rejected, drawsSubmitted/Accepted, drawsDropped{Handle,State,Range,Data}).
- Changed: GraphicsExtension (submitPlan, sealPlan embeds + pins, isReferencedNow for flush/drain), NullBackend (v3 validation + drawLog), render/PlanLowering.h (lowerToSubmission; resolver returns GeometryHandle; no material resolver), tools/gfx_ui_probe.cpp.
- Tests: new test_stage82b_submit.cpp (1,608 checks); test_stage8_render.cpp lowering rewritten + integration (770 checks); registered in the matrix and the validator.
- Verified (GCC 13 x86-64): see the matrix result in the delivery message. NOT verified: Clang, NDK, ARM64, real GL.
- Docs: cpp/docs/GraphicsUpload_8_2b.md. The older cpp/docs/GraphicsRender_8.md describes the v2 lowering (lowerToFramePlan, material resolver): superseded by the 8.2b doc.
- Delivery: the zip is now a graphics-only OVERLAY (extract over the project root; nothing is deleted). Excluded: everything in cpp/ outside shared/graphics, extension/graphics, core/{Batch.cpp,Batch.h,Color.h}, foundation/{Log.h,Profiler.h}, buildA7.sh; tests other than graphics/batch + their runners; tools other than the gfx ones; ENGINE_*.md, docs/, examples/, java-res-assets/. check_module_deps.py is whole-engine and stays in the full project.

# Stage 8 part 2a: geometry upload (Nov 25 2026, contract + NullBackend + extension tables; FramePlan still v2)

- Owner decision: "go with your proposal" to D-1..D-7 of GraphicsUpload_8_2_Design.md. This is 8.2a; 8.2b (submitPlan, sealPlan embedding, FramePlan v3, lowering) needs its own go.
- Changed (shared/graphics, deliberate contract change): GfxHandle.h (GeometryHandle), GfxTypes.h (geometry vocabulary, retainedGeometryBudgetBytes), IGfxBackend.h (createGeometry/destroyGeometry), IGraphicsService.h (geometry calls, stats, onGeometryFailed). tests/graphics/backend_surface.txt updated.
- Changed: extension/graphics/GraphicsExtension.{h,cpp} (geometry table/queue, parallel to textures), null/NullBackend.h (geometry methods + faults).
- Tests: new tests/graphics/test_stage82_upload.cpp (130,716 checks); registered in run_graphics_matrix.sh and validate_gfx_platform.sh. test_stage7_scene.cpp: per-section check counts printed (to explain 6062 on device vs 6106 on x86), and the oversize-bone-count call now uses real storage (GCC -Warray-bounds false positive in optimized configs).
- Verified here (GCC 13 x86-64): stage82 and stage7_scene x 8 configs, parity matrix 8/8, backend-surface / id-opacity / no-global-state guards. NOT verified: Clang, NDK, ARM64, real GL.
- Docs: cpp/docs/GraphicsUpload_8_2a.md.

# Stage 8 part 1: render graph, scene planner, plan lowering (Nov 25 2026, CPU side only)

- Owner decisions: "graph now, upload as a separate step"; passes Opaque + Alpha + Shadow + UI + skinned.
- New (header-only, no new .cpp): extension/graphics/render/{RenderGraph.h, ScenePlanner.h, PlanLowering.h}. RenderGraph: pass/resource declaration, validation (cycle, read-before-write, unordered writers, limits), deterministic order. ScenePlanner: PreparedScene + StaticBatchSet -> value-only RenderPlan (Shadow/Opaque/Alpha/Ui passes, back-to-front alpha, nearest-first chunks, skinned draws with palette references, shadow casters against the light frustum, draw cap). PlanLowering: RenderPlan -> FramePlan v2 pass data in a PlanArena through an IPlanResourceResolver port; reports what v2 cannot carry.
- Unchanged: all of shared/graphics (byte-identical to the Stage 5 tree), IUiRecorder, IGraphicsService, IGfxBackend, FramePlan (v2), GraphicsExtension (sealPlan still writes no passes), UiRecorder, FontManager, the Stage 7 scene layer, core/Batch.*, buildA7.sh. Nothing in the running engine uses the new code.
- Changed: tests/run_graphics_matrix.sh and tools/validate_gfx_platform.sh (new suite), tools/gfx_ui_probe.cpp (instantiates graph/planner/lowering for the no-global-state and symbol scans). New test helper tests/graphics/scene_test_support.h.
- Tests: tests/graphics/test_stage8_render.cpp, 763 checks: graph validation + 300 random DAGs vs a reference Kahn, planner on a hand-made scene (partition, orders, skinned data, ranges, sealed/value-only), shadows vs the legacy frustum code, pass on/off, draw cap, invalid input, LOD choice, odd part sizes, lowering (fields, resource list, drops, empty/failed plans), 50 randomized scenes vs an independent model.
- Mutation check: 27 defects injected in the render code; 4 survived the first suite (skinned key bit, LOD choice, shadow distance radius, odd part sizes), tests were added, all 27 are now caught.
- Verified here (GCC 13, x86-64): 11 suites x 8 configs (plain, ASan, UBSan, TSan, release, a7like, noexc, a7noexc) all PASS (88/88) incl. stage8 763 checks x 8; legacy parity matrix 8/8; boundaries 299 files 0 violations; no-global-state/backend-surface/id-opacity/standalone OK; shared/graphics byte-identical to Stage 5; validator quick run 21 PASS / 0 FAIL / 3 SKIP.
- NOT verified: Clang, NDK/Android, ARM64 (run sh tools/validate_gfx_platform.sh --out validation_out_termux in Termux), real GL, performance. NOT done (separate upload step, needs owner approval): mesh/material upload, FramePlan v3, extension integration (sealPlan embedding passes), render targets, post pass.
- Docs: cpp/docs/GraphicsRender_8.md. Source fingerprint (validator method): f86181a027135c82.

# Stage 7 scene store, static batching, culling, LOD, skin preparation (Nov 24 2026, CPU side only)

- New (header-only, no new .cpp): extension/graphics/scene/{SceneMath.h, SceneTypes.h, MeshStore.h, SceneStore.h, StaticBatcher.h, SceneCull.h, SkinPrep.h, SceneCollector.h}. Per-instance CPU MeshStore and SceneStore (retained proxies, immutable snapshots), static bake into spatial chunks with vertex-clustering LOD (port of render/StaticBatching.cpp), chunk culling/LOD selection/ordering (port of the render/DrawCalls.cpp loop), per-proxy sphere test, bone-palette packing, and a collector that turns a snapshot + camera into a value-only PreparedScene.
- Unchanged: all of shared/graphics (byte-identical to the Stage 5 tree), IUiRecorder, IGraphicsService, IGfxBackend, FramePlan, UiRecorder, FontManager, core/Batch.*, the legacy render/ and world/ code, buildA7.sh. Nothing in the running engine uses the new code.
- Changed: tests/run_graphics_matrix.sh and tools/validate_gfx_platform.sh (new suite), tools/gfx_ui_probe.cpp (instantiates the scene layer for the no-global-state and symbol scans).
- Tests: tests/graphics/test_stage7_scene.cpp, 6106 checks: legacy parity (frustum, model matrix, chunk cull/LOD/sort, LOD clustering, node sphere test, bone packing; verbatim legacy copies), mesh/scene store validation and handle lifecycle, snapshot isolation, bake geometry/bounds/alpha/LOD/caps/retry/determinism, collector accounting and sealed-output guarantees, instance isolation, 60 randomized scenes against an independent model.
- Defects found while writing it: tests assumed one chunk for a box straddling a cell boundary (legacy behaviour is to split it); a comparison-only NaN guard (!(x >= a)) is folded away under -ffast-math: replaced by bit-level tests, collector now also rejects non-finite cull settings.
- Verified here (GCC 13, x86-64): 10 suites x 8 configs (plain, ASan, UBSan, TSan, release, a7like, noexc, a7noexc) all PASS incl. stage7 6106 checks x 8; legacy parity matrix 8/8; boundaries 296 files 0 violations; no-global-state/backend-surface/id-opacity/standalone OK; shared/graphics byte-identical to Stage 5; mutation check: 27 injected scene-layer defects, all caught.
- NOT verified: Clang, NDK/Android, ARM64 (run sh tools/validate_gfx_platform.sh --out validation_out_termux in Termux), real GL, performance, any integration with the engine or FramePlan. Not ported: instanced vegetation, shadow-only chunks, GPU upload, occlusion culling, spatial index.
- Docs: cpp/docs/GraphicsScene_7.md. Source fingerprint (validator method): 9c9e4cbe4bc5749e.

# Stage 6 text, font and glyph management (Nov 24 2026)

- New (header-only, no new .cpp): `extension/graphics/text/{GlyphSource.h, Utf8.h, FontManager.h}`: `IGlyphSource` port (host supplies glyph bitmaps; no font library in the module), strict UTF-8 decoder, per-instance `FontManager` (font handles, glyph cache, CPU atlas pages, layout, R8 atlas texture versions via the existing `createTexture`, retirement of superseded versions, missing-glyph policies, diagnostics).
- Changed: `extension/graphics/ui/UiRecorderPorts.h` (+ `IUiTextProvider`, `IUiGlyphEmitter`, `UiGlyphQuad`, `UiTextReport`), `extension/graphics/ui/UiRecorder.h` (`text()` now goes through an optional provider; `setTextProvider`; new reject reasons `TextBadString`, `TextBadFont`; text stats; internal `quadCore`). Without a provider `text()` behaves exactly as in Stage 5.
- Unchanged: everything in `shared/graphics`, `IUiRecorder`, `IGraphicsService`, `IGfxBackend`, `core/Batch.*` (byte-identical to the Stage 5 zip), `buildA7.sh`.
- Tests: new suite `tests/graphics/test_stage6_text.cpp` (401 checks: UTF-8, creation/invalid fonts, glyph cache, layout vs independent model, recording through extension+NullBackend, missing glyphs, invalid input, multiple fonts, lifetime/versions/context loss, instance isolation, segments, randomized comparison, Stage 5 regression). Added to `tests/run_graphics_matrix.sh` and `tools/validate_gfx_platform.sh`; `tools/gfx_ui_probe.cpp` now also instantiates the text layer (no-global-state and symbol scans).
- Defect found by the test matrix: `std::isfinite` is unreliable under buildA7's `-ffast-math` (a7like/release/a7noexc failed); replaced by a bit-level test.
- Verified here (GCC 13, x86-64, 1 core): graphics matrix 9 suites x 8 configs; stage6 401 checks x 8 configs (plain, ASan, UBSan, TSan, release, a7like, noexc, a7noexc) all PASS; legacy parity matrix 8/8 (340 checks); boundaries 288 files 0 violations; surface/id-opacity/no-global-state/standalone OK; validator quick run 19 PASS/0 FAIL/3 SKIP; mutation checks: 14 text-layer defects injected, all caught except one equivalent mutant (null-string guard duplicated by the provider).
- NOT verified: Clang, NDK/Android, ARM64 (run `sh tools/validate_gfx_platform.sh --out validation_out_termux` in Termux), real GL rendering, any real FreeType glyph (no host adapter written), performance.
- Owner device run (Termux, clang 21.1.8 aarch64): 37 PASS / 1 FAIL / 2 SKIP. The only failure was test_stage6_text under the buildA7 flags (clang.a7, 3 checks, the NaN/inf metrics cases). The first fix (bit patterns in the test) did not cure it (second device run, same 3 failures). Current hypothesis, not reproducible here (no clang): Clang >= 18 under -ffast-math treats float parameters/returns as never NaN/inf, so the module's by-value finiteness test was folded away. FontManager now tests the bits of the stored object through a pointer, and the test writes NaN/inf bits into the field directly. Needs a re-run on the device.
- Docs: `cpp/docs/GraphicsText_6.md`.

# Stage 4.7 platform validation and contract review (Nov 22 2026)

- Identity: `Handle::make` masks all fields; `InstanceIdAllocator(first, last)` partitions; instance ids outside 1..1048575 make the instance born Closed (`invalidInstanceId`); limitation for overlapping allocators documented (`cpp/docs/GraphicsIdentity.md`) and pinned by tests.
- Tooling: `tools/validate_gfx_platform.sh` (+ `tools/gfx_a7_flags.txt`): buildA7.sh flag-drift check, NaN scan, multi-compiler builds/tests, object-level independence scan, NDK cross-build and adb run when available; never reports PASS for what it did not run.
- Matrix: new configurations `a7like`, `noexc`, `a7noexc`; new suite `test_stage47_identity` (262 checks).
- Docs: `GraphicsIdentity.md`, `GraphicsPlatformValidation_4_7.md`, `validation_sample_gcc13_x86_64.md`, roadmap and fault-injection scope in `GraphicsModuleArchitecture.md`.
- No Clang, NDK or device was available here: those results are NOT VERIFIED.

# Stage 4.6.1 hardening (Nov 21 2026)

- API: `plansExecuted` -> `plansConsumed`; `IGfxBackend::execute` pure; new pure `planContractVersion()`; `FramePlan` v2 (`resources`); `FrameState::Failed` + `MisuseKind::FrameFailed`; `GraphicsConfig::abortOnInvariant`; new stats (`plansFailed`, `planResourcePinsLive`, `destroysDeferredByPlan`, `invariantViolations`, `backendPlanVersion`, `planContractMismatch`).
- Behaviour: plans pin the backend objects they reference, native destruction of pinned objects is deferred (`flushDestroyQueue`); a throwing `execute` fails the plan and the frame until `abortFrame`; backend/extension plan-version mismatch refuses the context (factory refuses the instance).
- Global state removed: `InstanceIdAllocator::processWide()` and `GfxDiag.h` (invariants are per instance; the old debug-build abort is now opt-in).
- Checks: B6 (standard-library-only system includes), backend surface lock, no-global-state symbol check, extended demo (three instances).
- Tests: `tests/graphics/test_stage461_hardening.cpp` (797 checks).
- Doc: `cpp/docs/GraphicsModuleArchitecture.md`.

# Stage 4.6 contract audit (Nov 21 2026)

- Fix: `PlanGuard` releases a sealed plan on every exit of `IGfxBackend::execute` (throwing backends no longer leave a re-executable plan).
- Contract comments: "executed" = CPU consumption only; plan valid only until `execute` returns.
- Tests: `tests/graphics/test_stage46_audit.cpp` (plan lifetime, re-entrancy, concurrency, sealed-plan lifecycle matrix, 12x4000-op invariant fuzz, id recycling, exception safety), `tests/run_gfx_id_opacity.sh` (13 compile-failure + 2 control snippets), B5 now covers every module.
- `tools/build_gfx_standalone.sh` now proves the include set (`-MM`), header self-containment, demo purity; Termux-friendly temp dir, optional `ldd`.
- Demo and docs state it proves construction/lifecycle only, not rendering. Report: `cpp/docs/GraphicsContractAudit_4_6.md`.

# Stage 4.6 (graphics module independence skeleton, Nov 21 2026)

- New `BackendResourceId` (opaque backend ids; `NativeId` removed), `FramePlan` + `PlanArena`, `IGfxBackend::execute`, `HostServices` (`IHostAssets/IHostLog/IHostPlatform`), declaration-only `GfxScene.h`.
- `endFrame` seals an (empty) frame plan, `finishFrame` executes it through the backend; backend call order now has `execute` between `endFrame` and `finishFrame`.
- `NullBackend` moved to `cpp/extension/graphics/null/` (namespace `gfx`, records plans); `app/GraphicsComposition` moved to `extension/graphics/GraphicsInstance` (+ `HostServices` overload).
- `tools/build_gfx_standalone.sh` + `examples/gfx_host_demo`: standalone host in an include sandbox. Boundary rule B5. New test `tests/graphics/test_stage46_contract.cpp`.
- No renderer behaviour changed; no runtime path uses the graphics extension yet.

# fix28 (Nov 11 2026)

## fix55 - graphics pipeline pass

Shaders
- Sky is drawn AFTER the opaque scene with a LEQUAL depth test (it writes depth 1.0): only pixels nothing else covers run the sky shader (atan/asin/pow per pixel). Before, it shaded the whole screen first and was overwritten.
- Fog / texture-LOD distance = view depth (clip.w) in every scene vertex shader: no length()/sqrt per vertex, identical in all programs.
- uSunL (unit sun direction) and uInvGamma are computed once on the CPU (LightSystem) instead of normalize(uSunDir) / 1/max(gamma) per pixel.
- Interpolated normals: one Newton step instead of normalize(). Point lights: squared-distance test (no sqrt outside the light). Near-shadow distance fade on squared distance.
- Mid / far shadow cascades: 1 depth compare (1 tap) instead of 4-tap bilinear; the near cascade keeps bilinear.
- (fix53) mid / far cascade coordinates are interpolated from the vertex shader in scene_static / scene_foliage.

C++ render
- VAOs (render/VertexArrays.*) for the static chunks in the scene, prepass and shadow loops: one glBindVertexArray per chunk instead of a buffer bind + 2-3 attribute pointers. Falls back to the old path without ES3 / OES_vertex_array_object.
- No per-frame sqrt in chunk culling, foliage instance culling, node culling or shadow caster culling (squared distances / L1 bounds).
- Shadows are in step with the scene: [Shadow] updateEvery = 1 in the base config and every profile (was 2 / 3), the mid cascade follows the same cadence (was every 2nd). The far cascade (static casters only) still re-renders on movement.
- depthPrepass = false everywhere (the chunk shaders have no discard in the opaque program; the prepass doubled the vertex work).

## fix54 - no post pass at native resolution

- [Graphics] vignette = 0, sharpen = 0: with the scene at native resolution nothing needs the post pass, and PostFX::anyEffect() is then false, so the scene renders straight to the screen (no offscreen target, no full-screen composite). Set either back above 0 to get the lean composite again.

## fix53 - shadow sampling, native resolution

- scene_static / scene_foliage: the mid and far shadow-cascade coordinates are projected per vertex (orthographic sun projection = linear, exact when interpolated) instead of two 4x4 matrix products per pixel. scene_shadow.glsl is split into nearShadow / blendCascades / cascadeSample / cascadeProj; shadow() (scene.frag) and shadowPre() (lean programs) share it.
- engine_config.toml: render resolution fixed at 1.0 (resolutionScale 1.0, dynamicResolution false, minResolutionScale 1.0; Balanced profile too). Low profile keeps 0.6 on purpose.

## fix52 - black static geometry

- Cause: UniformMirror tracked only uniform locations < 256, but uBones[216] occupies 216 consecutive locations, so uniforms declared after it (exposure / gamma ...) landed above 256 and were never replayed on scene_static / scene_foliage (they lit everything black). Limit is now 2048, the replay loop is bounded by the highest recorded location, and an out-of-range uniform is logged.
- scene_static / scene_foliage vertex shaders no longer read varyings back (local fogDist / lp / ln instead).

## fix51 - variants rebuilt, lean post composite

- Fix: the fix50 log showed `[Variants] 'scene_static' ... unexpected attribute slots: 0 variants built`, i.e. every mesh fell back to the full shader (a regression). ProgramCache.compileAndLink never bound attribute slots, so aPos = 0 / aUV = 2 only held by linker luck. It now pins aPos 0, aNorm 1, aUV 2 before every link.
- PostFX: a separate lean composite program (one scene fetch, sharpen taps only while sharpen is on, vignette) is used whenever bloom, chromatic aberration and grain are off; the full composite (3 chromatic fetches + bloom fetch + sin() grain hash per pixel) only runs when one of them is on.
- PostFX goes through UniformMirror, so the mirror's idea of the current program stays correct after the composite.

## fix50 - crash fix, shader split, lean fog/ambient

- Crash: `UnsatisfiedLinkError ... API_markTextureOpaque(unsigned)`. RenderAPI.h declares `API_markTextureOpaque` / `API_isTextureOpaque` at global scope but RenderGlobals.cpp defined them inside `namespace RenderInternal`, so libmain.so had an undefined global symbol. Both are now defined at global scope.
- Shaders renamed `.vs/.fs` -> `.vert/.frag` (all loaders updated).
- No more `#ifdef` shader switches: one source pair per system (scene = characters/ground/fallback, scene_static, scene_foliage). Shared GLSL lives in scene_shadow.glsl / scene_lighting.glsl and is spliced in by `ShaderSource_load` (`#include`). `SceneVariants_build()` loads each pair itself.
- scene_static / scene_foliage: fog factor and hemispheric ambient are computed per vertex (the fragment shader only scales the ambient by the shadow). The full program keeps per-fragment fog (the ground is a huge quad; exp() of an interpolated distance would be wrong there).
- UniformMirror skips glUniform* calls whose value the full program already holds (and no longer bumps the replay version for them).

- STYLE FILES: alpha:style="name.xml" on ANY view loads assets/Styles/name.xml: <background>/<gradient>/<stroke>/<shadow>/<pressed>/<text>/<padding>/<opacity> and a <vector> of <path pathData fillColor fillColor2 strokeColor ...> (M L H V C S Q T A Z). The vector is rasterised once on the CPU (view/VectorRaster: anti-aliased fill / stroke, even-odd, gradients) into a texture shared by every view using the file; Button.SetStyle("x.xml") switches at run time (fields are reset first, same-style calls are no-ops via View::styleName). "glass" / "accent" still work. Docs: the STYLE FILES block of view/XmlInflater.h. Loaders are set at boot (AndroidEntry; API_createTextureRGBA in render/TextureLoader.cpp). tests/test_vector_raster.cpp (18) + tests/test_styles.cpp (every shipped style parses and draws).
- BGMI-style HUD: assets/Styles/hud_*.xml (cut-corner dark glass slots, orange active state, pills, discs, panel with an orange header line); match.xml uses them; ALL borders removed (match.xml border attributes, the glass / accent button looks have no outline unless alpha:outline is given, joystick outer borders transparent). Coins moved under the FPS text.
- Ammo text printed floats ("30.000000 / 120.000000"): the dictionary values are cast to int (Weapon.AmmoMag / AmmoReserve) and every number in Backpack / Inventory text is built with Num().
- Recoil rework: each shot kicks the camera ONCE, when the bullet leaves, and the kick STAYS (Camera.gs: pending kick turned into the aim at camera.kickRate, no spring, no recovery, no shake, no AbsorbTurn). Removed: the spring / shake code, Weapon KickRecovery / ShakeDeg (+ WeaponData fields and tomls), Camera3D.ShakeStep call.
- Green blood made large and bright (hit_blood.toml, DepthTest off) and a log line ('Particles: preset ... loaded') the first time a preset is used.

# fix27 (Nov 11 2026)
- Ammo: WeaponData MagazineSize / ReserveAmmo / ReloadTime / Price in Weapons/<n>.toml; Weapon.gs keeps a magazine and spare rounds per weapon, no fire while reloading, an empty magazine reloads by itself, switching cancels a reload; Weapon.Holster() / Armed() / IndexOf() / GiveAmmo().
- Inventory: Inventory.gs (static: 2 weapon slots + 1 throwable + coins) and Backpack.gs (HUD script): slot bar at the bottom, ammo line + Reload button by the fire stick, Backpack panel (select / Drop) and Store panel (weapons: a free slot, else replaces the one in hand; owned weapon = ammo for a quarter of its price; Molotov 150). Start 1500 coins, a kill pays 75. The old per-weapon button row (Hud.gs LabelSlots/TickSlots, PlayerMover Bind/PollWeaponButtons, match.xml weaponSlot3..7) is removed.
- Molotov.gs (on BulletBeam): ballistic bottle, breaks on the world / a character, leaves a 3.2 m pool of GREEN fire for 7 s (fire_green preset, additive, rising) that burns enemies (8 per 0.5 s). Presets molotov_bottle / molotov_splash / fire_green, placeholder textures fire_blob.png / molotov_bottle.png.
- Hit effects: green blood (hit_blood preset, hit_blood.png) together with the leaves (Bullet.gs hit.effect2).
- Strafe: speed is cut to move.strafeSpeed (0.65) the moment the stick is past the arc, falling to backSpeedMin (0.5) straight back.
- Environment.toml: fresnel 0, pbrRoughness 0.90, pbrSpecular 0.20 (the sky-reflection on houses came from the cheap environment specular x Fresnel), saturation 1.18.
- Placeholder art: all PNGs under assets/ (hit_leaf, hit_blood, fire_blob, molotov_bottle) are generated stand-ins.

# fix26 (Nov 11 2026)
- <Environment alpha:config="Environment"/> is back in the scene file: assets/Environment.toml (sections [Lighting] [Shadow] [Fog] [Sky] [Surface] [Grading] [Post]) overrides world.lgt + engine_config.toml [Graphics]. Applied on scene load (kept across the Light3D load), restored to the engine_config.toml look when the scene unloads (EngineSettings_beginScene / EngineSettings_applyEnvironment; the [Graphics] parsing is now one shared applyGraphicsTable). Tuned values: warmer sun, cool sky ambient, hemisphere ambient 0.7, slightly deeper shadows, fog sun-scatter, wrap 0.2, small fresnel, exposure 1.15 / gamma 2.40 / contrast 1.08. The shaders themselves are unchanged (they already do PBR + hemisphere + fog scatter; these were mostly switched off). tests/test_environment.cpp.
- Aim assist: acquisition cone aim.coneDeg = 6 degrees (was: only the exact hit-box), kept up to coneHold 1.4x wider once locked; the pull stays soft.
- Jump: JumpForce 4.2 -> 3.4 (apex 0.90 m -> 0.59 m at g 9.81), PlayerMover default too.
- Movement: the player's velocity now ramps (Acceleration seconds to full speed, stopping 60% of it) instead of snapping.
- Crash (logcat 07:20:42, AlphaSim thread): free() of a non-pointer value 0x431e4145 (= the float 158.25): heap corruption, cause not found by reading; see the response for the symbolising steps.

# fix25 (Nov 11 2026)
- Hit leaves (particle system): new world/ParticleSystem (ParticleMaterial / ParticleEmitter preset / Particle / pool; P += V dt, V += A dt, drag, alpha = lerp over the lifetime), drawn by world/ParticleDraw.cpp as ONE batched camera-facing triangle list per material through the Line3D triangle renderer (no scene nodes, no new shader). Script: Particles.Burst("hit_leaf", position, direction) (Runtime/ParticleBindings). Presets: assets/Particles/<name>.toml (hit_leaf.toml: 12-20 green leaves, life 0.25-0.45 s, size 0.08-0.16 m, spread cone, slight gravity, drag, random spin, fading alpha). Bullet.gs spawns it at the hit point when the damage is REGISTERED on a living enemy ([Export] hit.effect, "" = off). assets/hit_leaf.png is a generated PLACEHOLDER leaf: replace it with your own texture of the same name. tests/test_particles.cpp (21 checks).
- Pre-existing (also on fix23): tests/test_input.cpp does not compile (touchById) and tools/check_module_deps.py reports foundation->io and loaders->render.

# fix24 (Nov 11 2026)
- Hit cast: Bullet.Hitscan is ONE Physics.Raycast(origin, dir, range, mask, shooter) (triggers included, the shooter's whole subtree ignored, layers default + hitbox + head). Physics.RaycastHitbox, physRaycastBullet and the pierce loop are removed. A dead enemy disables its root capsule and every hit-box (Enemy.DisableColliders), so a body never stops a shot. gather() `ignore` now skips the node AND its descendants.
- Strafe: facingLimit 60 (NW..NE = -60..60), hysteresis 2 deg (facingHysteresis).
- Aim assist: soft magnet, pulls to the BODY only (never the head); strength fades with distance (full inside aim.nearDist, gone at the weapon's AimRange, new WeaponData.AimRange / Weapons/*.toml); softer maxSpeed / minPull.
- Body hit-box enlarged (capsule radius 0.22 -> 0.30, height 0.9 -> 1.0) on Player and Enemy prefabs.
- Camera RightOffset: Cameras/Default.toml RightOffset / RightOffsetADS (already read by Camera.gs).
- Profiler box: Settings > Show Profiler (engine key hud.profiler, [Debug] showProfiler, default off); no longer tied to Show FPS.
- Floating damage number removed: UI.FloatText binding, cpp/game_ui/FloatText.cpp and its hooks are deleted.
- Frame pacing: the simulation step is frame-locked (SimThread::notifyFrame after the swap; the old 60 Hz timer remains only as a fallback); Java requests unbuffered touch dispatch on DOWN.
- Sprint FOV boost removed (Camera.gs, CameraData, Cameras/Default.toml); the unused sprint button lookup is gone.
- LoadDataObject: a repeated toml key now lets the LAST one win; a key that matches no [Export] field, or a value of the wrong type, is logged (LOGW) instead of silently keeping the default.
- Build fix: isPartOf moved above gather() inside the anonymous namespace (the forward declaration made calls ambiguous).
- Not built on device: C++ edits are unverified by a compiler. gscheck: COMPILE OK. Host tests: 68 checks, 1 failed (test_scene_v2 line 50, also fails on the fix23 zip).

# fix19 (Nov 9 2026)  - A/B reading (outdoors, everything off 45-47 FPS / 22 ms; shadows+far+mid on: no change; post on +1.3 ms; PBR specular on +5 ms; all on 32 FPS / 31 ms;
  indoors with everything off 28 FPS / 35 ms). The scene is only 42-62k triangles / ~100 draws: it is fragment-bound, not geometry- or draw-call-bound.
- Culling audit of the 130-item list (see the reply): 21 have / 16 partial / 44 missing / 49 not applicable to a GLES2-linked mobile forward renderer.
- Static chunk loop (render/DrawCalls.cpp API_drawStaticBatches): frustum -> distance -> NEW projected-size test (render.cullMinAngle, default 0.002 rad) ->
  NEW nearest-first draw order (render.sortOpaque, 2 m steps, Settings > Nearest-first chunk order to A/B) -> LOD copy beyond lodDistance. No allocation in the loop.
- Profiler row 13 "Cull N chunks fr -x far -y px -z lod n" (box is 13 rows of 24 au now); Prof::countCull.
- Lobby stage: Cube3D slab 9 x 0.1 x 6 -> one Quad3D (alpha:size="9,6") at y = 0. The match ground was already a Quad3D + QuadCollider3D. The old
  Levels/World_v1.xml (v1 format, loaded by nothing) still has its Cube3D ground. tests/test_scene_v2.cpp updated.

# fix18 (Nov 9 2026)  - second profiler reading: still GPU-bound (frame 61 ms; GPU segments sh 26 / sc 74 / post 55 / ui 7 - they sum past the frame time because
  on a tile-based GPU the scene's fragment work finishes at the next pass boundary, i.e. inside "post": read them as proportions, scene+post ~ 80%)
- Settings > Debug: three A/B switches next to Shadows / Far shadows: Mid shadows, PBR specular (off = the lean diffuse path), Post effects (off = draw straight to the
  screen, no scene target / composite; latched per frame in PostFX::Begin). Keys shadow.mid / render.pbr / render.post.
- Far shadow map: rendered only when the player has walked a fifth of farRadius from where it was last drawn (static casters only), not on a timer.
- engine_config.toml: resolutionScale 1 -> 0.75 (44% fewer scene pixels), midRadius 60 -> 0 (44 / 60 / 75 m were three maps over almost the same area), farResolution 256 -> 512.

# fix17 (Nov 8 2026)  - first profiler reading: GPU-bound (GPU 70-116 ms, CPU submit mostly blocked inside "post"), shadow GPU 18-30 ms, fill 8.5 Mpx/frame
- engine_config.toml [Shadow] resolution 4096 -> 1024 (the near map was 16.7 Mpx per pass, 64 MB of depth sampled by every pixel; touched 98 MB / total 205 MB).
  The rest of the file is the one pasted from the device (radius 44, mid 60/512, far 75/256 ...).
- Shadow passes are depth-only: colour writes off, only depth cleared, the colour attachment is discarded at the end of each pass (glInvalidateFramebuffer through
  eglGetProcAddress, ES3 contexts only - the build links libGLESv2 alone).
- Profiler: GPU time is now split per segment: sh (shadow passes) / sc (scene + sky) / post / ui. The HUD box has spacing 0 so all 12 rows fit (two were
  falling out of the box under the sprint / scope buttons).
- scene.fs: pbrSpecular = 0 is a lean path (diffuse + hemispheric ambient only, no BRDF) to A/B the PBR cost; back-facing-to-the-light pixels skip the BRDF.

# fix16 (Nov 8 2026)
- Profiler box (top left of the match HUD, shown with Settings > Show FPS): foundation/Profiler.{h,cpp} (counters, 0.5 s window, report rows),
  render/GpuProfiler.{h,cpp} (EXT_disjoint_timer_query: shadow passes vs the rest; without the extension a glFinish() sample every 8 frames),
  Engine.ProfilerEnable / ProfilerLineCount / ProfilerLine, ui/match.xml `profiler-box` (12 rows), DebugPanel.gs fills it twice a second.
  Rows: FPS / frame / sim ticks per s; CPU submit (GL thread) with shadow, scene, anim, post, ui split; GPU ms (shadow / other);
  draw calls and triangles per pass; texture binds, touched MB and total registered MB; render-target fill (shadow vs scene Mpx);
  animation+skinning ms and skinned draws; physics ms per tick (worst step); scripts ms per tick; RSS and heap allocations per frame
  (global operator new is counted; compile with -DALPHA_NO_ALLOC_COUNT to drop that hook).
  Hooks: GL_DrawArrays / GL_BindTexture wrappers, the raw draw calls in DrawCalls / ShadowPass / PostFX / Batch, RenderInit + GLGuard +
  GltfLoader texture registration, WorldRender (shadow block, updateAnimatedNodes), AndroidEntry (onRender, simTick, fixed / update / late).
  tests/test_profiler.cpp covers the report rows.

# fix15 (Nov 8 2026)
- CameraData did nothing for EyeHeight / Distance / RightOffset: Camera.gs re-reads camera.EyeHeight / camera.Distance every frame (debug sliders) and the
  scene element's alpha: values overrode the data in Awake. Now the data is pushed into the camera. AdsZoom 8 was also stuck at FovMinVertical (35 deg):
  the minimum now narrows with the zoom. Cameras/Default.toml = the values you sent.
- Weapons: kicks cut (Rifle 1.9 -> 0.55 deg up / 0.15 sideways, Pistol 0.9, Shotgun 2.0, Sniper 2.5) and every spread value raised (x1.3 .. x1.8).
- Crosshair: idle minimum size 20 -> 46 AU (Hud.gs crosshairMin); it still grows with the spread, which is bigger now.
- PlayerMover.gs rotation: movement direction (stick, camera-relative) and facing are separate. Facing = camera heading +- 45 deg while moving (never turns
  around; straight back keeps the side the body is on), eased with 1 - e^(-rate*dt) (frame-rate independent), speed drops linearly to 0.45x as the movement
  goes from 45 to 180 deg off the camera; ADS / firing: the body follows the camera heading, the stick only strafes. [Export] move.facingLimit /
  turnRate / aimTurnRate / backSpeedMin.
- scene.fs: PBR lighting (Cook-Torrance GGX + Smith + Schlick, energy-conserving diffuse, sky/ground reflected as ambient specular, same BRDF for the
  point lights, ACES tone mapping kept). Defaults pbrRoughness / pbrMetallic / pbrSpecular in engine_config.toml [Graphics] (new uniform uPBR).
  NOT done yet: normal / metallic-roughness / AO maps (the glTF loader + its geometry cache carry only the base colour texture), SSAO (the scene depth
  is a renderbuffer, not a texture) and Forward+ tiled lights.

# fix14 (Nov 8 2026)
- Link fix: `gLightVP3` was defined inside namespace RenderInternal but declared global in RenderAPI.h (dlopen: cannot locate symbol "gLightVP3"); now defined globally next to gLightVP2.
- Player / Enemy / LobbyCharacter prefabs: `@+id/ext_character` now loads `res://Models/Character_Arm.glb` (was Animation/Character.gltf). The .glb is not in this zip: put it at assets/Models/.

# fix13 (Nov 8 2026)
- Build: `UIBindings.cpp` used the undeclared `UIUnit::` (the class in ui/UIUnit.h is `UI`); now `UI::height()/scale()` + the include.
- Camera.gs: recoil returns to the aim held before the burst (a burst climbs while shots keep coming, up to maxRecoil, then eases back; a pull
  against the recoil by the player or by the aim assist pays it off, so the aim never settles below where it started); shake cap 0.06 -> 0.012 rad;
  Rifle KickPitchDeg 1.1 -> 1.9, ShakeDeg 0.35 -> 0.10 (other weapons' shake lowered too).
- AimAssist.gs: pull never below minPull, higher maxSpeed, tracking of the target's own movement (share = AimStrength * aim.trackGain), a locked
  body/head is kept a little past its hit-box edge (recoil no longer drops it each shot), works while scoped too; AimStrength raised on all weapons.
- scene.fs: faces turned away from the sun were never shadowed (factor forced to 1.0) so wrapped light + full ambient bleached the dark side of
  every object; they are now fully shadowed, fading in over the first 0.15 of N.L.
- Cascaded shadow maps: NEAR (radius) + MID (midRadius/midResolution/midBias, texture unit 3) + FAR (farRadius ...), cross-faded; far fades at its rim;
  mid and far refresh every 2 * updateEvery frames; engine_config.toml now enables all three (it had farRadius = 0 = a single map).
  Perf knobs if FPS drops: midRadius/farRadius = 0 (that cascade off), *Resolution 512, updateEvery 3.

# Stage 9 - script-driven loading, overlay layer, CardView, dead code (not built on device)
- **No loading UI in C++.** `game_ui/LoadingScreen.cpp` is deleted, with `showProgress`, `setBarRange`, the `showLoading` / `setProgress` / `ticking` hooks, `kBootBarShare` and every `updateLoadingProgress` call. Start-up: the Java splash covers the window until the FIRST scene is loaded (`Qua.isCoreReady()` is now set when boot finishes, even if the load failed). After that a script owns the loading screen: `ui/loading.xml` is an overlay canvas (`alpha:overlay`, `alpha:persistent`, `alpha:modal`) declared once in `Levels/Lobby.xml`; `scripts/Loading.gs` runs on a view of it and reads `SceneManager.IsLoading()` / `LoadProgress()` / `LoadLabel()`.
- `SceneManager.request(def, mode, bool async)` (was `showProgress`); `LoadFile(..., async)` in G#. While a scene loads the simulation thread does NOT step the game: `simTick` only updates persistent scripts (`ScriptSystem::UpdatePersistent`); the old "pause ticking" hook is gone.
- **Persistent canvases / scripts**: `<Canvas alpha:persistent="true">` survives a Single load, and the view scripts inside it are marked persistent (`ScriptSystem::MarkPersistent`; `DestroyAll()` keeps them, `DestroyAll(true)` at shutdown removes them).
- **Overlay**: `alpha:overlay="true"` on a view = drawn after everything else and touched first (`View::overlay`, `UIOverlay` queue, `ScreenManager::draw/onTouch`); on a `<Canvas>` = an overlay screen (`ScreenManager::addOverlay`), `alpha:modal` swallows touches while visible. G#: `view.Overlay`.
- **CardView** (`view/CardView.h`, `<CardView>` / `<Card>`): cornerRadius, cardBackgroundColor, strokeColor / strokeWidth, elevation, contentPadding, onClick. Bound for G# (`GetComponent<CardView>`).
- Toast: the drop shadow is gone (the UI has none).
- **Dead code**: 55 functions that were only declared and defined, never called (animation, compat, view, world, engine, math...), removed with their declarations. No new compile errors against the stub-header syntax check.
- **Fixes after the first device log**: the theme (`ui/theme.xml`, every `@color/...`) was loaded by the deleted `LoadingScreen.cpp`, so all tokens were unknown (invisible text, default colours) - it is now a boot step ("Loading UI theme...", `XmlUI::loadTheme` restored). `SCREENS.screenW/H` and `TOAST.screenW/H` were also set there: they are set again on resize (the toast was placed against a 0-size screen). `loading.xml` has its own full-screen backdrop view. DebugPanel bool rows no longer double the `dbg-b-` id prefix.
- `loading.xml`: the backdrop view is anchored (in an `orientation="none"` canvas only anchored children resolve `match_parent`). Diagnostics added to `engine.log`: `rig 'humanoid' applied to ... N clips, M bones` / `no animator` / `no mesh animator` (T-pose), and `Font N px has no atlas texture` (text that is never drawn).
- **Engine bugs found from the device logs (not data problems)**:
  1. `alpha:rig` was parsed (`SceneNodeDesc.rig`) but `applyRigToNode` was never called, so no character ever got its clips: T-pose everywhere. `spawnDescs` now applies the rig after a glTF with a skeleton is loaded (empty rig = the default rig).
  2. A script's `Instantiate()` runs on the simulation thread, which has no GL context: the character's textures/VBOs were created there (the logcat shows its images decoded on the sim thread): white model. `spawnDescs` now queues the mesh load + rig for the GL thread (`requestSpawnMesh`, done in `flushPendingGLWork`; `TDWorld::onGLThread()`); the node exists at once, its mesh arrives a frame later.
  3. The "Attaching scripts" load step runs on the simulation thread and used to inflate the XML canvases there: every font / image texture they created had no GL texture, so every `TextView` was blank. New GL-thread step "Building UI..." (`Hooks.buildUi`) inflates them; `Font::drawText` also uploads a missing atlas texture instead of drawing nothing.
  4. `AnimData` remembered `(meshIdx, rig)` pairs across scene unloads while mesh indices restart at 0: the next scene skipped loading the clips (`AnimData::forgetApplied()` on unload).
  5. `AnimStates::setState` remembered the state even when no clip was found, so one early miss froze the character forever; it now remembers it only when a clip played.
- **G# combat in the owning file** (Unity style: `TakeDamage(attacker, damage, head)` -> `OnPlayerHit` / `OnPlayerDeath`, no global event hub, no delegates): `PlayerMover.gs` (`OnPlayerSpawned`, `OnPlayerHit`, `OnPlayerHealed`, `OnPlayerDeath`), `Enemy.gs` (`OnEnemySpawned`, `OnEnemyHit`, `OnEnemyDeath`: it also counts the local player's kills), `Bullet.gs` (`OnBulletHit` calls the target's `TakeDamage`). The first event-hub attempt was removed; the body easing it added to the player was the cause of the extra up-and-down shake and is gone too. Style: `scripts/STYLE.md`.
- **Match weapon slots**: `Weapon.Count()` was 0 until the weapon's own `Awake` ran, and the HUD and the player script asked earlier (every slot hidden, no taps); it is now asked lazily, and `Hud.gs` keeps looking for the weapon until it exists.
- Lobby characters: `lobby.faceYaw` is 0 (they face the camera).
- **No screen transition animation**: `ScreenManager::push/pop/replace` switch instantly (no slide, no `offsetX`, no `update`, no `applySlideX`).
- Known: `tools/check_module_deps.py` reports `NEW foundation->io (1)` (`foundation/DataObjectList.h` includes `io/FileSystem.h`); it was already failing in stage8.

# Stage 8 - scene-owned config, spawner NodeObjects, XML UI, collider debug draw
- **No UI in C++. All UI is XML, all behaviour is G#.** `game_ui/GameScreens.cpp` and `GameTheme.h` are deleted. Every screen is a `<CanvasXml>` + `<Canvas>` node of its scene (SceneUi inflates it while the scene loads, BEFORE the scripts attach, shows it when `alpha:show="true"`, destroys it with the scene):
  - Lobby scene: `ui/lobby.xml` (nested layouts, no screen math) - LobbyScreen.gs, LobbyStage.gs (the lobby music starts there too).
  - World scene: `ui/match.xml` = the match HUD **and the debug panel** - Hud.gs (sprint / scope / crosshair / weapon slots: labels from `Weapon.Count/Name`, the equipped one lit with `Button.SetStyle("accent")`), DebugPanel.gs (Settings button, every slider / switch row, FPS / HP / shadow-preview visibility, live stats), DebugActions.gs; `ui/settings.xml` = the settings page ("settings" canvas, `UI.Push("settings")` from the panel) - SettingsPage.gs.
  - New natives: `Engine.GetFloat/SetFloat/GetBool/SetBool(key)`, `Engine.Fps()`, `Engine.StatLine(i)` (Runtime/EngineBindings.cpp, one table of keys), `Button.SetStyle("glass"|"accent")`, `ImageView.ShowShadowMap()`. XmlInflater: Slider, `Button bgImage`, shared `XmlUI::applyButtonStyle`; Layout resolves `match_parent` of anchored children.
  - The engine owns NO screen (see Stage 9: the loading screen is `ui/loading.xml` + `Loading.gs`). `game_ui/FloatText.cpp` is the UI.FloatText effect (no screen, no views from XML).
  - AndroidEntry no longer builds / rebuilds / switches screens; a size change only re-lays them out (`SceneUi::onResize`). Rebuilding views used to leave scripts holding destroyed buttons.
- **Touch fix**: a Button / Switch / Checkbox / EditText is now always a real UI hit. A script-polled Button without a background (START) on the right half of the screen was treated as a camera swipe and its tap never arrived.
- **No GameConfig, no game.cfg**: `assets/game.cfg`, `GameConfig.{h,cpp}`, `Config.*` (script API) and `[Export("path")]` lookups are gone. `foundation/EngineSettings.h` + `engine/EngineSettings.cpp` hold only the engine's own knobs, read from `engine_config.toml` (`[Render] [Shadow] [Graphics] [Ui] [Debug]`, `gSettings`). Game data is DataObject toml, XML attributes and scripts.
- **Diagnostics are warnings now**: LOGI is compiled out, so engine.log only keeps LOGW/LOGE. `LobbyScreen.gs` (awake / START tapped / load requested), SceneManager (`request:`, `pump: starting op`, `scene ... ready`) and the boot-finished line log at warning level, to trace the START button. Remove them once START is confirmed.
- **assets/scenes/ -> assets/Levels/**: `scenes/` (the scene XML files) and `Scenes/` (the SceneData tomls) differed only by case; on the device the two merged / one replaced the other, so the boot scene's toml was not found and the loading screen stayed at "Ready". Scene files now live in `assets/Levels/` (`Scenes/Lobby.toml` `File = "res://Levels/Lobby.xml"`). Never keep two folders whose names differ only by case.
- **Boot safety net / diagnostics** (AndroidEntry.cpp): when loading ends the log says `boot finished: top screen 'X', boot scene screen 'Y'`; if the loading screen is still on top the engine shows the boot scene's screen and logs an error (the lobby-after-"Ready" bug: send that log line if it still happens).
- **game.cfg lost `player` and `camera`**: they are `alpha:` attributes now. `<Character3D alpha:skinWidth alpha:stepUp>`, `<Camera3D alpha:fovDefault alpha:distance alpha:rightOffset alpha:eyeHeight alpha:maxPitch alpha:minPitch>` (prefabs/Player, Enemy, scenes/Lobby). New natives `Camera3D.EyeHeight / Distance / RightOffset` (Camera.gs reads them instead of `Config.Float("camera.*")`). Unwritten attributes keep the engine defaults (GameConfig.cpp).
- **Scenes own their spawner**: World_Scene.xml has `<NodeObject alpha:name="MatchSpawner">` with `MatchSpawner.gs` (was MatchStart.gs, hosted on the Canvas); Lobby.xml hosts LobbyScreen.gs / LobbyStage.gs on a `<NodeObject>` (was a Node3D).
- **UI moved from C++ to XML**: `ui/lobby.xml`, `ui/match.xml` (the HUD / "home" screen), `ui/settings.xml`. GameScreens.cpp only inflates them, binds views by id (HUD) and fills data-dependent bits (weapon slots, sprint icon, panel sizes). The debug panel stays C++ (engine tooling). XmlInflater now supports ImageView, ScrollView, Switch, Checkbox, EditText, Joystick, `borderColor/borderWidth/shadow/glass`, `Button style="glass|accent"`.
- **`[Debug] draw-colliders = true`** (engine_config.toml): draws every collider (box green, sphere cyan, capsule orange, mesh bounds purple, trigger yellow) via `API_drawDebugWireLines`.
Not compiled on a device (no NDK here): the changed C++ was syntax-checked against stub headers, scripts with tools/gscheck (COMPILE OK), parser with tests/test_scene_v2.

# ALPHAENGINE – changes (8 items)

1. **FPS** – glGetError after every wrapped GL call is now opt-in (`GLCHECK=1 ./buildA7.sh`); post effects (bloom/vignette/grain/sharpen, offscreen FBO + 6 passes) off by default; lean `scene.fs` (1-tap shadow filter); single shadow cascade (`farRadius 0`, `radius 20`); static batches are spatial chunks with frustum + distance culling, vertex-clustered LOD copy beyond `render.lodDistance`, and feed the shadow pass (only chunks near the player); model textures capped at `render.maxTextureSize` (1024) with mipmaps.
2. **Mesh/type verification** – the loader logs one `[Node]` line per object (type, mesh, verts, collider, batch) and `LOGE`s when a declared mesh/primitive failed to load or a `MeshCollider3D` has no mesh. Cube3D/Capsule3D always use the built-in primitive.
3. **Character3D** – no template flag. `PlayerCharacter` is a real node; the first participant adopts it (renamed to the participant name), others are `cloneNode`d from it (clones now get unique ids). A node nobody adopts is switched off.
4. **Static batching** – see 1; StaticBody3D meshes are baked once into chunks.
5. **Scene XML** – `World_Scene.xml` rewritten in the `<AlphaScene>` format; `SceneLoader.cpp` rewritten to parse it (`alpha:` prefix ignored, `@+id/…` ids, `<Transform>`, `<Mesh3D>` component, Box/Sphere/Capsule/Mesh colliders, nested nodes).
6. **solid removed** – field, XML attribute, `Collision3D.Solid` script property and docs. Collision comes only from colliders; `MeshCollider3D` = `ColliderShape::Mesh` (world-triangle cache). Ground got an explicit `<BoxCollider3D/>`.
7. **Weapon** – bone attach now uses the full `parent * bone * local` matrix (bone basis re-normalised), drawn with a new full-matrix path (also in shadows). Its `<Transform>` is relative to the bone.
8. **Polish removed** – spec, fresnel, hemisphere, wrap, grade, dither, ground noise, fog glow, post effects; cfg keys neutralised.

---
# Round 2 – performance + collision

- **Render scale**: `render.resolutionScale` (game.cfg, default 0.75). The 3D scene is drawn at that fraction of the screen and upscaled; the HUD stays full-res. Set 1.0 for native. Shadow map 1024.
- **Collision cache**: the old 8192-triangle cap silently cut the house off, and the whole house was ONE node, so every step tested all of its triangles. Triangles are now split into ~3 m chunks (cap 65536), so a query only touches nearby ones.
- **Skin width**: 0.5 cm -> 3 cm (`player.skinWidth` in game.cfg).
- **Jiggle**: the sweep rests one skin from a wall/floor, but depenetration pushed whenever closer than one skin, so they fought every step. Depenetration now starts at half a skin; ground detection uses a wider probe on a copy of the position, so grounded no longer flickers.
- **Colliders keep their shape**: the loader already created `CapsuleCollider3D` as a Capsule, but the character move never tested registered Box/Sphere/Capsule colliders at all (they only affected ground probing), and the old fallback treated every one as a box. New `resolveRegisteredColliders` tests each as its own shape (capsule-vs-capsule, capsule-vs-sphere, capsule-vs-box) inside the normal movement.
- **Ground** is a `<MeshCollider3D/>` again (same triangles-based behaviour it had with `solid`).

## Round 2 (FPS, collision, jiggle)
- **Collision cache**: the old cap of 8192 triangles silently cut big models off, and one big model was one giant AABB (every triangle tested each step). Now up to 65536 triangles, split into ~3 m chunks; a query only touches nearby chunks (`MAX_NEAR_TRIS`).
- **Skin width**: 0.5 cm -> 3 cm, tunable in `game.cfg` (`player.skinWidth`).
- **Jiggle**: the sweep stopped one skin from a surface while depenetration pushed out whenever closer than one skin (same boundary: ping-pong). Depenetration now triggers at half a skin; "grounded" is tested on a copy with 2-skin reach, so standing still no longer flickers.
- **CapsuleCollider3D / SphereCollider3D / BoxCollider3D**: they were loaded with the right shape, but the character controller never collided with registered colliders at all (only mesh triangles). It now resolves each as its real shape (capsule vs capsule, sphere, box).
- **Ground** is a `<MeshCollider3D/>` again (proven swept path, no tunnelling through a thin box).
- **FPS**: 3D scene renders at `render.resolutionScale` (0.75) and is upscaled, HUD stays full-res; shadow map 1024.

## Round 3
- **Doorway**: there was no step-up at all (a raised door sill stopped the capsule dead). `MoveAndSlide` now lifts, moves, drops (game.cfg `player.stepUp`, 0.35 m; `Character3D.StepOffset` from scripts).
- **Shadow fade**: the near shadow map fades out over its outer 25% instead of ending in a line (and skips the lookups there).
- **UI**: HUD buttons round (weapon slots too; Settings untouched), UI drop shadows off everywhere (`gUIShadows`), HP bar 170x12 AU, sharp corners, "HP" label on its left.
- **Scene transforms**: rotation X/Z was ignored (yaw only) in drawing, static batching and collision. All three now use the full position/rotation/scale matrix. The load log prints each node's pos/rot/scale.
- **FPS**: shadow map re-rendered every 2nd frame (`shadow.updateEvery`), render scale 0.7, near/far 0.15/300 (depth precision).

## Round 4
- **Blinking dark/light plane**: caused by my `shadow.updateEvery=2`: on skipped frames the shadow map was not bound to its texture unit (the sky/UI passes rebind it), so every other frame sampled the wrong texture. `API_rebindShadowMaps()` now rebinds it on skipped frames.
- **Shadow fade**: world-distance fade from 75% of `shadow.radius` to 100% (full strength up to 75%, none at 100%), new uniforms `uShadowCentre` / `uShadowRange`.
- **Corner attraction**: `CollideAndSlide` projected the motion onto a NON-unit wall normal (edge/corner contacts have a short horizontal part), so part of the motion into the wall was kept. The normal is normalised now.
- **Doorway**: step height 0.35 -> 0.5 m (the house is scaled 1.5x). New `[Block]` log line (about 2/s while pushing into something) names what is in front of the capsule at 5 heights plus the step-up attempt result.

## Round 5 - bug fixes + upgrade STAGE 1 (VM)
**Fixes**
- **Everything oscillating except the camera**: two fixed-step loops ran (the sim thread's, and `TDWorld::update`'s own), so the interpolation alpha was out of phase with when positions were committed (a 20 ms sawtooth on every moving thing; rigidbodies were also stepped twice). One clock now: alpha = time left in the sim thread's accumulator + wall time since.
- **Attracted to walls / no [Block] log**: the step-up accepted a few cm of progress, so touching a wall "climbed" its baseboard (and then `wall` was false, hence no log). A step now needs ~full forward progress and support under the capsule centre.
- **Capsule radius 0.2 -> 0.3** (`World_Scene.xml`).
**Stage 1: new G# VM, modules**
- `cpp/vm` replaced by the GS_threading G#; engine patches re-applied and listed in `cpp/vm_patches/README.md`.
- `assets://modules/` works: `gs_vfs.h` + `FileSystem::assetRead/assetExists/assetList`; modules shipped in `assets/modules`.
- Task runtime: `import threading;` for every script, `scripts/EngineLoop.gs` + `ScriptBridge::Pump(dt)` each tick.

## Stages 2 + 3
**Stage 2 - value types are G# structs**
- `Vector3`, `Bounds`, `PhysicsMaterial` are `struct`s in `assets/api` (no `new`: `Vector3{1, 2, 3}`, operators, `Vector3.Up` ...). `Runtime/StructCodec.h` converts C++ <-> script struct at every native call; the old native struct bindings are gone. All scripts migrated (`new Vector3(..)` -> `Vector3{..}`).
- VM fixes needed for structs (vm_patches): struct-typed members / properties / call results / operator results are typed as the struct (sema + codegen); structs from another unit keep struct-ness and field order.
- Desktop-tested: native get/set/args/returns/nested Bounds/copy semantics round trip.
**Stage 3 - packages**
- Every `assets/api/*.gs` (and the generated service declarations) is `package AlphaEngine;`. Scripts start with their own `package` + `import AlphaEngine;` (shipped game: `AlphaGame`); `ScriptBridge` enforces this and names the file.
- One compiled unit of package sections (cycles between classes work); `import` of a package of the unit loads nothing; `import lang;` / `import threading;` load from `assets://modules`.
- See `cpp/docs/PACKAGES_AND_STRUCTS.md` and `cpp/vm_patches/README.md`.

## Stage 4 - enums + scripts upgraded to the current language (+ two VM fixes)
**VM (cpp/vm/gs_reginterp.h)**
- A struct (or class) with a static field of a struct type crashed the VM when the field's type was the struct itself (`static Vector3 Zero`): the default value was built for the static slot too, recursively. Static slots are skipped now.
- `new V[n]` of a struct type: all elements were the same object (`arr[0].X = 1` changed every element). Each element is its own zero struct now.
- Tested on desktop with the real compiler + VM (opt 0 and 3): static fields, copy on read/store, array element writes, 2000-element array, struct arrays as class fields.
**Stage 4**
- `GameState` is an enum (Lobby / Match / MatchOver); `GameState.gs` holds only the enum. The old flags class is `Session.gs` (`Session.State`, Sprinting, Aiming, Firing, Kills, InLobby, GodMode ..., `Session.Stage` as a static Vector3).
- `EnemyState` (Enemy.gs), `AnimState` (AnimStates.gs, `AnimStates.Name()`), `GameMode` + `FriendState` (Lobby.gs) replace the magic ints / strings.
- ScriptBridge accepts a script file that declares only an enum/struct named like the file.
**All scripts upgraded**: `-x` instead of `0.0 - x`, `Vector3{}` for zero, `Node` instead of `GetNode()`, `Mathf` (new assets/api/Mathf.gs) instead of per-script PI / twoPi / angle loops, `(a - b).Length()` instead of hand-written distance, Lobby.gs uses `PartyMember[]` / `Friend[]` struct arrays, stale comments fixed.
**Verified on desktop only**: every script compiles together with the engine API (real lexer/parser/sema/codegen); Lobby.gs (old vs new, 45 dumps incl. join/ready/kick/leave/accept) and AnimStates (old vs new, 80 input combinations) give identical output. NOT built or run on a device; Enemy.gs / PlayerMover.gs etc. are compile-checked only.

## Fix: device crash in Scene.SpawnDisplay (SIGSEGV, Value::toNumber, GSStructMarshal<SVec3>::fromValue)
Cause (found from logcat_2026-10-21_16-40-50.txt, reproduced on desktop, present since stage 1-3 - not stage 4): the engine bound a native `Vector3.Lerp`, so the bridge registered `CVector3;` as a NATIVE class. With a native class of that name every script `Vector3{..}` was built as an empty shell (0 slots); the first native that took a Vector3 read slot 0 of an empty vector.
Fix: the VM ignores native registration of a class the scripts declare as a struct (`scriptDeclaresStruct`), and the dead native `Vector3.Lerp` binding is removed (the struct's own script `Lerp` is the implementation). Verified by registering the clashing native class in the desktop harness: the struct has 3 slots again.

## Fix: "null reference" in Enemy.FixedUpdate / PlayerMover.FixedUpdate (logcat_2026-10-21_17-53-34.txt)
Cause (VM code generator, pre-existing since stage 1-3): `transform.Position`, `transform.Rotation`, `Node.Name`, `GetTransform().Position`, `pool[i].Active`, `slotName[i].Text` - a native property read whose receiver is a PROPERTY of the script's base class, a method call, or an array field - had no static class type in `exprClassType`, so it compiled to a plain field read on a native object and threw "null reference" at run time (device lines map to `float target = rot.Y` in PlayerMover.TickMovement and `float dx = op.X - pos.X` in Enemy.PickTarget).
Fix (cpp/vm/gs_regirgen.h): `exprClassType` now types a property of this class/base, a call of a method of this class, a call that returns a native class, and an element of an array field. Reproduced on desktop with the engine's real native-binding code (Class::bindProperty + StructCodec), fixed, and audited: the bytecode of all shipped scripts had 11 functions reading `Position` untyped (plus Rotation, WorldPosition, Id, InheritRotation, Active, Text, Label, Visible); none remain.
Regression: all scripts compile; Lobby and AnimStates old-vs-new output identical; struct tests pass.

## Stage 5 - scene manager, separate Lobby scene, loading screen with progress bar, LoadSceneAsync, Single / Added
See cpp/docs/SCENES.md.
- **engine/SceneManager.{h,cpp}** (new): scene registry (`assets/scenes.json`), `request()` from any thread, `pump()` once per frame on the GL thread: a load is a list of small steps run one per frame (the bar really advances); queued loads run in turn; `LoadScene` = blocking variant without the loading screen.
- **Single** pauses the simulation, destroys the old scene's scripts on the sim thread (`ScriptSystem::DestroyAll`), unloads the world (`TDWorld::unloadScene`, `API_unloadScene`: meshes / textures / batch / skybox, renderer kept) and loads the new scene. **Added** loads on top and attaches only scripts.json entries that name the scene.
- **ScriptManifest** is split: `Compile()` once at boot, `Attach(scene)` per scene. scripts.json entries take `"Scene"` / `"Scenes"`, and keys may be `"Node@Scene"`.
- **Separate Lobby scene**: `assets/scenes/Lobby.xml` (environment, light, camera, stage). LobbyStage.gs builds the party characters at `Session.Stage` (now the origin; the far-away stage spot and `Session.InLobby` are gone), LobbyCamera.gs aims the camera (the lobby rig is out of Camera.gs, which belongs to the World scene).
- **START** in the lobby calls `SceneManager.LoadSceneAsync("World", SceneMode.Single)`; the World scene shows the match HUD when ready. Debug panel: new **Back to lobby** button.
- **Boot** now ends by loading the boot scene through SceneManager (the old "Attaching scripts / Finishing up / Starting scripts / Optimizing" steps are SceneManager's); the boot steps fill the first 45% of the bar.
- G#: `SceneManager` (LoadScene, LoadSceneAsync, Progress, IsDone, ActiveScene, IsLoaded, IsLoading, Generation, SceneCount, SceneName), `SceneMode`, `AsyncOperation`; Roles.gs rebuilds when `Generation()` changes.
**Verified on desktop**: SceneManager's state machine (step order, monotonic progress, Single unloads / Added does not, queued loads, blocking load) with fake world / script / sim-thread implementations; the file compiles (`-fsyntax-only`) against stub headers; all scripts compile with the new API. **NOT compiled with the NDK or run on a device**: AndroidEntry.cpp, GameScreens.cpp, ScriptManifest.cpp, ScriptBindings.cpp, RenderInit.cpp, WorldUpdate.cpp changes were reviewed by hand only - send the build log if the Termux build complains.
Known limits: an additive scene cannot be unloaded on its own yet; world state kept in G# statics must be reset by the script (Session.Reset()).

## fix6
- Bullet.gs: OnBulletHit received `ch.Node`, which does not exist on a Character3D (the character IS the node) -> null reference, so no hit ever damaged anybody. Now passes `ch`.
- Camera look sensitivity doubled (Cameras/Default.toml, CameraData.gs, Camera.gs defaults): normal 0.006 rad/px, ADS 0.0045.
- FPS: `draw-colliders = true` rebuilt and re-uploaded up to 40000 collision triangles (~720k floats) every frame. The mesh wireframe is now built only when the collision-triangle cache changes and uploaded once (API_drawDebugWireLinesStatic). Set draw-colliders = false in engine_config.toml for a clean FPS reading.

## fix7
- PlayerMover.gs: movement is immediate (velocity = stick velocity the same step, zero the step the stick is released). Removed the acceleration smoothing and the turn-anticipation creep (and their fields); only the body's facing still eases.
- Gravity: kDefaultGravity -18 -> -9.81 (real). soldier.toml JumpForce 3.24 -> 4.2 (~0.9 m jump at real gravity).
- CharacterBody.cpp: the pull-down onto the ground after a bump/slope is 0.10 m (was up to 0.30 m): bodies fall off ledges instead of being sucked down them.
- New log "[Character] '<name>' root capsule r= h= stepUp=" at spawn (SceneLoader, NodeRegistry clone): the logcat showed r=0.64 while the prefab capsule is r=0.2 h=1.7; the source of 0.64 was not found in this zip.

## fix8
- Physics layers: `alpha:layer` / `alpha:mask` on any collider element (world/Layers.h: 0..31 or default | character | hitbox | projectile; mask = list "default,hitbox" | all | none). Two colliders interact only when each mask has the other's layer. A character's ONE root capsule is layer `character`, mask `default` (collides with the world only); the head / body colliders on bones are layer `hitbox`, mask `projectile` (bullets only, they never stop a body); bullets are layer `projectile`, mask `default,hitbox`. Prefabs updated. Layers filter what blocks a mover (registered colliders, mesh triangles, groundProbe, headClearance), bullets and contact events.
- Collision solver (Collider.h): exact swept sphere vs triangle (face / edges / corners) for a column of spheres no more than one radius apart (the old solver tested 3 points, approximated edges with a 4% margin, and backed off twice the skin); crease handling for inside corners; broad phase on the swept bounds. Registered boxes: exact vertical-capsule-vs-AABB distance (the old 3-point test could miss a thin shelf) and sub-stepped depenetration so a fast move cannot tunnel through a thin collider. New host test tests/test_collision_solver.cpp.
- engine_config.toml: Free Fire / BGMI style look (see the comment in [Render]); draw-colliders = false.

## fix9
- Character capsule (Player, Enemy, LobbyCharacter prefabs): alpha:radius 0.62, alpha:height 1.24 (height = 2 x radius: the capsule is a sphere), alpha:center 0,0.62,0 (= height / 2, so the debug wireframe matches).
- Unified penetration correction (Collider.h SolvePushOut, CharacterMovement.cpp resolveContacts): all contacts of a pose (registered colliders AND mesh triangles) are gathered first and answered by ONE displacement: walls push horizontally only, contacts are taken deepest-first (independent of triangle order), the result clears all of them at once, contradicting contacts (squeezed between facing surfaces) fall back to the depth-weighted average, length capped at one radius per pass. Replaces the per-triangle Gauss-Seidel that moved the capsule after every push (the jitter on sharp / asymmetric / protruding geometry) and the separate mesh-then-box passes. When the contact list is full the shallowest contact is replaced, so which contacts count never depends on visiting order.
- tests/test_collision_solver.cpp: order independence, stacked / squeezed contacts, wall-vs-floor lift, length cap, and a pinch-wedge walk (no slide-direction flips, no push back) for r=0.3/h=1.8 and the r=0.62/h=1.24 capsule.

## fix10
- Collider.h CollideAndSlide: rewritten as a plane-clipped slide (iterative, not recursive). Each bounce adds the touched surface's plane to the set hit so far and the next velocity is the closest one to the ORIGINAL velocity that moves into none of the planes (slide along one plane, along the crease of two, or none) - never a deflection of an already deflected velocity. The old code only compared against the previous bounce, so in an inside corner (the Peak faces with normals (-0.07,0,1) and (-0.76,0,0.66) of the logcat) the body crawled out along the second face and was pushed back next step: a +-0.03 m oscillation every step. Reproduced in tests/test_collision_solver.cpp (testInsideCorner) and fixed: the body comes to rest in the corner.

## fix11
- Jitter (logcat 4, Peak corner at 8.78,0.03,39.70: moved=0.014-0.018 every step): the sweep backed off one skin ALONG THE PATH, which leaves skin*cos(angle) from a wall met at a slant - inside the depenetration threshold (skin/2), so each push-out undid the approach. CollideAndSlide now backs off one skin along the surface NORMAL (cos clamped at 0.2) and looks that far ahead. Reproduced in tests (testObliqueRest: rested 0.0198 from the wall before, skin after). Character3D.PushOut (a separate sphere-based push-out with its own radius+0.02) now runs the same unified resolver (charDepenetrate), so nothing disagrees about where the body rests.
- Collision Resolution Step Limit: engine_config.toml [Physics] collisionSteps (default 4, 1..16). Every bounce of the swept slide and every depenetration pass is one step and increments a counter; at the limit the move ends where it stands (one skin clear of the last surface, remainder dropped) so reaching it cannot push the body anywhere new (tests: testStepLimit for limits 1..6). CollideAndSlide(..., maxBounces, ..., int* stepsUsed).
- Collision overhead: the triangle gather box is the capsule's bounds swept ALONG the move (was grown all round by the move length) plus the skin look-ahead.
- Headshot: Bullet.gs treats a hit on the character's HeadCollider as a headshot: damage x WeaponData.HeadshotMult (new; Rifle 2, Pistol 2, Shotgun 1.5, Sniper 3), red damage number.
- Aim assist (AimAssist.gs rewritten): aims at the real BodyCollider / HeadCollider bounds (the old fractions of ch.Height broke when the capsule became 1.24 high); the body is the default, the head only while the crosshair is inside the head hit-box (hysteresis aim.headHold), nothing carries over between enemies; the pull is a smoothed velocity (angle / AimTime, capped aim.maxSpeed 1.6 rad/s) added to the player's drag, fading while the player turns away - no snap.
- Recoil: every shot kicks the camera up and a little sideways (WeaponData KickPitchDeg / KickYawDeg / KickRecovery), taken in over a few frames, then settling back (Weapon.gs collects, Camera.gs applies; Session.NoRecoil and RecoilEnabled switch it off).
- Character rotation (PlayerMover.gs): no start-up lag (1440 deg/s walk, 1800 aim, arrives exactly); when the remaining angle is about a half turn the body goes round the way the stick heading was swept (left -> right through forward, from behind through backward).
- Movement: in the air the stick steers; with no stick the body keeps its jump heading, sprint speeds it up along that heading (never toward the camera); the body faces the heading it moves along.
- Camera: CameraData.MinDistance (default 0) and Clearance (default 0.2); spring arm refined by bisection (no more step-sized jumps), the eye-off-surface nudge that popped on/off removed, all easings frame-rate independent.
- Rendering: bloom off by default (its blur passes were added by the fix8 graphics config). No other render-path overhead found by reading (see the reply).

## fix12
- ROOT CAUSE of "moves too fast" (and jump / health / enemy tuning ignored): Match.Spawn registered the participant AFTER Scene.InstantiatePrefab, but the character scripts read their data with Match.CharacterOf(node) in Awake, which runs inside InstantiatePrefab - it found nothing, so every character ran on the scripts' built-in defaults (walk 4.5, sprint 8.0, jump 7.5) whatever Characters/<id>.toml said (the logcat's moved=0.160 per step is exactly 8.0 m/s). Registered before instantiating now. Expect the toml values (soldier: walk 4.0, sprint 5.7, jump 4.2) - retune them in the toml. There is no world-unit factor anywhere in the movement path.
- Headshot: a cloned prefab's children are renamed "HeadCollider(Clone)", so the name test never matched. The head hit-box has its own physics layer, head = 4 (world/Layers.h, prefabs, bullet mask "default,hitbox,head"); Bullet.gs reads Collision3D.GetLayer().
- Fire stick: ui/match.xml draws the crosshair and the full-screen scope overlay FIRST (behind everything); they used to come after the sticks and sat on top of them.
- Bullet spread is configurable per weapon (WeaponData SpreadDeg / SpreadAdsDeg / SpreadMoveDeg / SpreadShotDeg / SpreadMaxDeg / SpreadRecovery / SpreadYawDeg); the old Recoil* fields (which were the spread) are gone. Weapon.SpreadAngle() is the cone half-angle (base + movement + firing).
- The hip crosshair is drawn exactly as wide as that cone on screen (tan(angle) / tan(fov/2) * screen height; new UI.ScreenHeight()), minimum hud.crosshairMin. The red crosshair tint is removed.
- Recoil and camera shake are stronger and per weapon (KickPitchDeg / KickYawDeg / KickRecovery, new ShakeDeg).
- Aim assist: no angles, no range (AimRange, AimFOV*, AimTime removed). It acts only while the view ray is inside an enemy's head or body hit-box (found by layer), pulling toward the head if inside the head hit-box else the body; each weapon has its own AimStrength (1/s). Smoothed velocity added to the player's drag.
- Rotation: the body turns to its heading instantly, every rendered frame (PlayerMover.Update -> ApplyFacing); the engine draws a Character3D's rotation as it is now instead of blending two physics steps (NodeHierarchy.cpp). Turn-speed fields removed.
- Camera: the spring arm retracts slower (SpringArmRetractSpeed 0.25) but is capped so the eye never gets within a sixth of the clearance of a surface - a glide in, not a snap, and no seeing through the wall (arm and side offset).
- NOTE: tools/gscheck only checks syntax, not member calls (a call to a non-existent method passes); the removed members were checked by grep instead.

## fix22 (Nov 10 2026) - render cost, hitscan, recoil, facing
- Render: scene.fs cheaper sRGB decode, point lights skipped outside their radius (diffuse only), depth invalidate before composite, shadow pass uses LOD chunks away from the centre, early view cull at the top of the node loop (nodeOutsideView), profiler refreshes with the Debug panel closed, lock-wait readout (Anim+skin line: lock GL/sim ms).
- Textures: opaque glTF textures upload as ETC2 RGB8 (render/TexCompress.*, [Render] compressedTextures), encoded once and cached as "<key>#etc2".
- Shooting is hitscan: Physics.RaycastHitbox (new native: world + bone hit-boxes) in Bullet.Hitscan; the bullet node is only a tracer. Weapon `Range`; BulletLife / BulletGravity removed.
- Camera: recoil / shake are angular-velocity springs; look input is low-pass smoothed (camera.lookSmoothing).
- Player: Hp 100, walk 3.0 / sprint 5.0 m/s, body always faces the camera, StrafeLeft / StrafeRight / WalkBack anim states (Walk clip until strafe clips exist).
- Spread -20%, recoil -40%, crosshair 76 au, UI corners sharp (cornerRadius 0).

## fix23 (Nov 10 2026) - Line3D, beam hitscan, joystick-arc movement
- New node `Line3D : Node3D` (scene / prefab XML, G# class assets/api/Line3D.gs): points, widths, loop, worldSpace, smooth, colour / gradient, texture + tile/stretch + UV, view / transform alignment, round caps, miter / bevel joins, additive, depth test / write, render queue. Native: nodes/Nodes.h, world/LineBuild.*, render/LineRenderer.*, assets/shaders/line.vs/.fs, Runtime/Line3DBindings.*. Not supported: custom materials, round joins, shadows.
- Shots: all weapons are hitscan; the bullet model, Bullet.prefab and the projectile pool are gone. `BulletBeam` (Line3D in World_Scene.xml, Bullet.gs) draws a beam from the weapon's `Muzzle` node (new in each Weapon*.prefab.xml: tune its Transform3D) to where the ray ended.
- Movement: stick inside +-45 deg of the camera forward: the body faces the stick; outside: strafe (body on the camera, StrafeLeft / StrafeRight / WalkBack, slower); no stick, air, aiming, firing: body on the camera forward.
- Build fixes: PhysicsQueries.cpp includes world/Layers.h.

## fix29 - HUD weapon slots, reload button
- Slots: flat dark panel + weapon silhouette (WeaponData.Icon) + "mag/reserve" bottom-left; no-icon weapons show their name. match.xml, Styles/hud_slot*.xml, Backpack.gs.
- Reload: bgImage ui/ui_reload.png (add the file to assets/ui/); the ammo text above it (tv-ammo) is removed; the button dims while reloading.
- New: ImageView.SetImage(path) (SceneUi::setImage, loaded on the GL thread), Weapon.AmmoMagOf/AmmoReserveOf, assets/ui/ui_wpn_rifle.png cut from the mockup, Inventory.ThrowableIcon.

## fix30 - slots, crosshair, jump, hit effects, fire button
- Slots: in a FrameLayout (orientation none) only ANCHORED children are laid out, so slotBg / weaponSlot (match_parent, no anchor) had no size: no background, no taps. Both now alpha:anchor="top_left".
- Crosshair: Hud.gs looked for Camera3D on the HUD canvas (always null); it now finds MainCamera, and the crosshair = base size (hud.crosshairMin 56) + the spread cone's width.
- Jump: Characters/soldier.toml JumpForce 3.4 -> 5.2 (PlayerMover.gs default too).
- Hit effects (hit_leaf, hit_blood): slower, narrower cone, shorter life, smaller start ball: they stay at the target.
- Fire stick: <Joystick alpha:knobImage="ui/ui_fire.png"/> (new XML attrs knobImage / outerImage); put your fire image at assets/ui/ui_fire.png.

## fix31 - aim assist, slots, joystick, crosshair, leaves
- AimAssist.gs: acquires an enemy when the view ray passes within aim.acquireRadius (cone-capped) of ANY point from the feet to aim.headMargin above the head; FORCEFUL pull (aim.pullBoost x AimStrength, aim.maxSpeed 3.2) while firing/scoped; gentle MAGNETISM otherwise; sticky TARGET ACQUISITION (aim.lockTime / aim.lockBias); SLOWDOWN (Session.AimSlow -> Camera.Look sensitivity) and FRICTION (Session.AimFriction -> Camera.Look smoothing rate).
- Slots: see-through fill; the weapon in hand has a yellow stroke on its border (hud_slot_active.xml); the throwable slot is a circle (hud_slot_round*.xml); slot row width 404au.
- Crosshair: size = base + spread cone using Session.Fov (published by Camera.gs); a jump opens the cone (Session.Airborne, Weapon.SpreadAngle).
- Joystick: knob/outer now share baseLayer() (the knob no longer draws above panels); alpha:dynamic="true" (View::hitTest; the stick jumps to a touch on its half of the screen). move-joystick is dynamic and first in match.xml.
- hit_leaf: wider, slower, longer-lived leaf burst (~1 m).

## fix32 - selected slot, HP bar, per-bullet recoil + roll, sideways leaves
- Selected slot vanished: Button.SetStyle("x.xml") ran on the script thread, where the style's vector texture (GL) cannot be created - a style never used by the XML (hud_slot_active, hud_row_active ...) came out empty. SetStyle of a style file is now queued (SceneUi::setStyle) and applied by pump() on the GL thread. Selected = the same panel + yellow stroke.
- Slots 52% opaque (was 35%); HP bar fill #CCCFD6DE (softer, slightly see-through).
- Recoil: only Weapon.Shoot kicks the camera (pitch, yaw sway, NEW roll twist: Camera3D.Roll, WorldRender applies it to the view; WeaponData.KickRollDeg; Camera.gs springs it back). The forceful aim-assist pull now eases in over aim.rampTime (0.18 s) so nothing jerks as the stick goes down.
- hit_leaf: new emitter key Forward (share of the kick kept along the burst direction) = 0.12: leaves fan out sideways.

## fix33 - camera recoil / weapon recoil / weapon sway / recoil compensation
- Weapons/<name>.toml now tells three things apart by key prefix: CameraRecoil* (the VIEW, Camera.gs; was Kick*), WeaponRecoil* (the weapon MODEL, new WeaponMotion.gs), Sway* (the model's idle / walk / turn motion, WeaponMotion.gs). RecoilEnabled stays the master switch; CameraRecoilEnabled / WeaponRecoilEnabled / SwayEnabled switch the parts.
- Recoil compensation (CameraRecoilCompensation / ...Delay / ...SpeedDeg): the camera lift stays until pulled back. The player's downward drag cancels what is owed; the game pulls back the CameraRecoilCompensation share of the rest after the burst.
- WeaponMotion.gs (attached next to Weapon.gs in Player.prefab.xml) offsets the model's local transform: a per-shot kick (back / pitch / yaw / roll, piling up to WeaponRecoilMax shots), breathing, a walking bob (Session.MoveRate) and a lag behind the camera turn (Session.LookYawRate / LookPitchRate, published by Camera.Look); sway is scaled by SwayAdsScale while scoped.
- Weapon.gs: TakeKick* -> TakeCameraRecoil*, + Model(), ShotCount(), CameraRecoilCompensation*().

## fix34 - manual recoil compensation only, lower camera kick, render fixes
- Removed the automatic recoil compensation (CameraRecoilCompensation* keys, recoilOwed, the auto pull-back): the lift stays until the player drags down. CameraRecoilPitchDeg / YawDeg x0.75 in every weapon toml (WeaponData default pitch 1.0 -> 0.8).
- core/Batch.cpp flush(): was glBufferData(7.3 MB, nullptr) + glBufferSubData(used part) on every flush (several per frame); now one glBufferData of the exact used size.
- compat/GLGuard.cpp safeUploadTexture (every TextureCache texture: OBJ materials, sky, particles, line textures): mip chain + LINEAR_MIPMAP_LINEAR for textures >= 32 px; they were LINEAR with no mips (far texels = cache misses).

## fix35 - AimAssist early rejects
- AimAssist.gs: an enemy beyond the weapon's aim range (+4 m) or more than ~53 degrees off the view ray is skipped before its hit-boxes are scanned (child walk, GetComponent, GetBounds): the profiler showed Scripts 5-7 ms/tick, and the draw waits for the tick (lock 3.6-5.9 ms).

## fix36 - depth pre-pass for the static chunks, dead shader varyings
- Cause found: scene.fs ends every textured fragment with a possible `discard` (alpha test), so on tile GPUs (Mali: forward pixel kill / early-Z update; Adreno LRZ) a wall drawn first is shaded in full even when a nearer wall covers it later. In a house interior most pixels are covered 3-5 times; outdoors the flat-colour ground path has few layers and ran 44-60 FPS.
- New: DEPTH PRE-PASS in API_drawStaticBatches (render/DrawCalls.cpp): the visible chunks are first drawn with assets/shaders/prepass.vs/.fs (position + UV, same 0.01 alpha test, no colour, polygon offset 1/1), then the scene shader runs with depth writes off + LEQUAL, so every pixel is shaded once. Program built in RenderInit.cpp (gPrepassProg, aPos=0 aUV=2); if it fails to compile/link the pre-pass is silently off. Setting: [render] depthPrepass = true (engine_config.toml), live switch Settings > "Depth pre-pass (A/B test)" (key render.prepass). The profiler's Draws row does not count the pre-pass draws.
- scene.vs / scene.fs: removed vDiff / vSpec (a per-vertex pow() specular and two highp varyings that the fragment shader never read) and the unused uSunDir in the vertex shader.

## fix37 - distance-based texture quality
- scene.fs: texture2D(uTex, vUV, lodBias) with lodBias = clamp((vFogDist - start) / range, 0, 1) * maxBias: the farther from the camera, the coarser the mip level read (every 3D mesh, characters included). New uniform uTexLod (x start, y 1/range, z max bias; 0 = off) uploaded by LightSystem_apply.
- engine_config.toml [graphics]: texLod = true, texLodStart = 10 (m), texLodRange = 50 (m), texLodBias = 2.5 (mip levels). Settings > "Distance texture quality (A/B test)" (render.texlod).

## fix38 - texture LOD, sky, lobby, loading screen, scopes, fire modes, armor
- Texture LOD: defaults raised (texLodStart 3 m, texLodRange 22 m, texLodBias +4 levels): the first version (10 m / 50 m / 2.5) added under one level at house distances.
- Skybox black in the match: API_clearSkybox() deleted the sky GL texture behind TextureCache (the lobby loads the same skyBox.jpeg first), so the match was handed a stale id. It now releases the cache reference instead.
- GhostTouch: already View.ghostTouch / alpha:ghostTouch in the engine. ui/loading.xml sets it false on the canvas and every block.
- Loading screen: new BGMI-style ui/loading.xml (header, tip card, squad list, full-width bar) + Loading.gs: ends only when the engine finished AND the scene reported ready (Session.SceneReady, set by MatchSpawner / LobbyScreen), then holds 100% briefly; 12 s timeout.
- Lobby: ui/lobby.xml rebuilt (profile card, code pill, wallet, side rail TEAM/FRIENDS toggles, team panel, friends panel, party strip, mode pill + START); Styles/lobby_*.xml; LobbyScreen.gs drives nav toggles and the dynamic button styles. Every id the script used is kept.
- Scopes: Scopes/<Name>.toml (ScopeData: Label, Zoom, SensitivityHorizontal / Vertical, Overlay, HideCrosshair); WeaponData.Scopes = ["Scope2X", ...] (the loader joins a toml string array with commas; ScopeNames() splits it); Weapon.CycleScope / CurrentScope; btn-scope-next in the HUD. CameraData: AdsZoom and SensitivityADS removed; SensitivityHorizontal / Vertical, FireSensitivityScale, DefaultScope added. Camera.gs reads zoom and scoped sensitivity from the equipped scope.
- Fire modes: WeaponData.FireMode = "Auto" | "Single" | "Burst" (+ BurstCount / BurstInterval / BurstPause), Pellets. Rifle Auto, Pistol and Sniper Single, Shotgun Burst x2 with 8 pellets.
- Armor: Armors/<Name>.toml (ArmorData: Slot Vest|Helmet, CoversBody / CoversHead, Absorb, Durability, DurabilityLoss, Price), ArmorSet.gs, CharacterData.Vest / Helmet (+ ParticipantData override). Enemy.TakeHit / PlayerMover.TakeHit run Bullet and melee hits through the armor; TakeDamage (fire, debug) bypasses it. HUD: vestBar / helmetBar beside the HP bar.

## fix39 - armed enemies, default armor, loadable lobby terrain
- Armor: CharacterData.Vest / Helmet now default to Vest_L1 / Helmet_L1, so every character (player and bots, including new ones) wears both; "" or "None" = none.
- Enemy.gs rewritten as a ranged AI: Patrol -> Chase (runs, RunSpeed, shoots on the move) -> Combat (holds AttackRange, strafes, backs off, fires bursts) -> Cover (low health or empty magazine: runs to a spot hidden from the target, reloads, comes back) -> Dead. Shots are Bullet.Hitscan (armor, headshots, damage are the victim's script). Melee Hit() and the Enemy* animation state keys removed; the bot plays the player's locomotion states via AnimStates.Locomotion.
- New: scripts/EnemyWeapon.gs + "EnemyHand" node (bone mixamorig:RightHand) in prefabs/Enemy.prefab.xml: the weapon prefab of CharacterData.Weapon, muzzle for the beam. New CharacterData fields: Weapon, RunSpeed, AimSpreadDeg, BurstShots, ReactionTime, CoverHealth, CoverTime, CoverRadius (Characters/enemy.toml updated; AttackRange is now the fighting distance).
- Lobby: StageData.gs + assets/Stages/Default.toml + prefabs/LobbyTerrain.prefab.xml: set Terrain to load your .glb (StaticBody3D + MeshCollider3D); the flat stage is hidden then. LobbyStage.gs centres the visible party members on the stage spot (a lone player stands in the middle) and reads spot / camera distance / spacing from the toml.
- Checked with tools/gscheck (COMPILE OK). Not built or run on device.

## fix40 - respawn, spawn points, teammates, red enemy outline, hit spark, smoother animation
- Leaves: hit_leaf.toml is lower/shorter/heavier (speed 0.6-1.5, spread 70, gravity 7); Bullet.gs flattens the burst direction (Y x0.2) so a head/shoulder normal no longer throws them up.
- New hit_spark preset (Particles/hit_spark.toml, Bullet [Export] hit.effect3): a flash of sparks right on the target at every registered hit.
- Spawn points: Teams/*.toml SpawnPos (Blue z=-20, Red z=+20); a participant's Pos is now an OFFSET from its team's spawn (Match.SpawnPosition). Participants: Player, Teammate_1, Teammate_2 (new, Blue, Characters/teammate.toml, AI) and 4 enemies (Red).
- Respawn: CharacterData.RespawnDelay (3 s). Player: eliminated -> HUD button "respawn-btn" pops up with "Respawn in N", then PlayerMover.ResetToSpawn (team spawn, fresh armor, 1.5 s spawn protection). Enemies/teammates: Enemy.gs counts the same delay, then teleports back, full health/armor/ammo, colliders and mesh restored.
- Red outline on every enemy of the local player: Mesh3D.OutlineColor / OutlineWidth (C++: scene.vs uOutline normal extrusion, a front-face-culled flat-colour shell pass in API_drawNode). NOT compiled or run on device.
- Enemy damage: the player had 0.3 s invulnerability after EVERY hit, which swallowed ~3 of 4 bullets of a 12 rounds/s rifle: removed (spawn protection remains). Enemy bullet damage 6 -> 8.
- Animation: AnimStates keeps Idle/Walk/Sprint with hysteresis (no flicker around a threshold), eases the playback speed, blends longer (0.22 s); Enemy.gs feeds it the speed/heading it REALLY moves at (smoothed), not the wanted velocity.
- fix40b: build error "no matching function for call to API_drawNode (17 arguments)": the outlineRGBW parameter had been added to the prototype of API_drawNodeShadow (same trailing parameters) instead of API_drawNode in render/RenderAPI.h. Reverted there, added to API_drawNode.

## fix41
- G# crash "field/method access on a non-object value" in Enemy.FixedUpdate (every tick): Enemy.ReadBody declared `float real` next to the existing `Vector3 real` (my animation edit); renamed to `moved`.
- Outline is now a thin line: scene.vs pushes the shell's vertices a constant number of PIXELS away from the silhouette (screen-space, aspect-corrected) instead of 3 cm in the world. Mesh3D.OutlineWidth = percent of the screen height (Enemy.gs: 0.3 = ~2 px at 720p). C++ not compiled.
- Aim assist works only while the fire stick is held (Session.Firing), hip fire and ADS; otherwise it is off, resets its target and does not slow or pull the look.

## fix42 - gameplay feedback
- New scripts/FeedbackHud.gs (+ static Feedback class), attached to the HUD canvas in World_Scene.xml; widgets dmg-flash / hit-white / hit-red / feed-text in ui/match.xml.
- Hit marker (white X; red + bigger for headshot / elimination) when the player's bullet hits an opponent (Bullet.gs); red damage flash scaled by damage and a slow red pulse below 30 % health (PlayerMover.gs); "ELIMINATED <name> +coins" and "You were eliminated by <name>" message line (Enemy.gs / PlayerMover.gs).
- Optional sounds: [Export] feedback.hitSound / feedback.killSound (empty = silent; no audio files were added). Not run on device.

## fix43
- hit_leaf.toml: sprites half the size (0.05-0.10 m), kick 0.3-0.8 m/s, spread 45 deg, start radius 0.06 (less scatter distance). hit_blood.toml: slower (0.2-0.7), heavier gravity (9), shorter life, smaller sprites: it stays close to the hit instead of rising.
- Full-screen damage flash and the low-health pulse removed (dmg-flash widget, FeedbackHud flash code, Feedback.Damaged/SetHealth and their calls).
- PlayerMover: the shooting animation (Shoot / ShootWalk) plays only when the fire stick is held AND the weapon can shoot (IsShooting(): not reloading, magazine not empty).

## fix44 - audit (G# scripts + engine)
Read in full: PlayerMover, Enemy, Weapon, Bullet, Camera, AimAssist, Hud, Match, Roles, ArmorSet, Inventory, Backpack, Molotov, DebugActions, Session, MatchSpawner, Scenes; engine: Character/Collision bindings, charTeleport, collider enable paths, render outline path (syntax-checked with host g++ + stubs), host tests.
Bugs fixed:
- Camera started looking at the map edge: after the spawn-point change the player spawns at z=-20 facing +Z but Camera.gs defaulted to yaw 0 (looks -Z). Camera.Attach and PlayerMover.ResetToSpawn now point the camera the way the player spawned facing (yaw = pi - heading).
- Teammates were treated as enemies at spawn (red outline, enemy voices, music ducking): Match.Spawn writes Character3D.Team AFTER the prefab's Awake, so Enemy.Awake read team 0. The group now comes from the participant's team.
- Music stayed ducked forever when the enemy that ducked it died (the duck timer sat after the Dead return); teammates no longer duck/speak.
- After the player's death the music was stopped for good (Audio.StopMusic): now ducked while eliminated and restored on respawn.
- An eliminated player's invisible body still caught enemy bullets (shots at teammates behind it were spent): colliders are switched off while eliminated (new Colliders.gs shared with Enemy.gs, which loses its own copy) and restored on respawn; eliminated bodies no longer fall (velocity held at zero).
- Session.PlayerAlive: an eliminated player no longer drives Session.Firing (aim assist pulled the spectator camera).
- A participant's Hp override (ParticipantData.Hp) was ignored for max health / respawn health (Enemy, PlayerMover).
- Perf: every bot scanned every scene node every fixed step to pick a target; now re-chosen every 0.3 s (or at once when the target dies / hides).
Tests: tests/ updated to the current scene (BulletBeam Line3D with 2 scripts, 5 HUD scripts, tuned hit_leaf values), cpp/input System::touchById restored (the test used it). All host tests pass except tools/check_module_deps.py: 2 layer violations (foundation/DataObjectList.h -> io/FileSystem.h, loaders/GltfLoader.h -> render/TexCompress.h), not fixed here.

## fix45
- Hit marker: the text "X" is gone; ui/match.xml hit-white / hit-red are vector-style views (Styles/hit_marker*.xml, four ticks rasterised at run time); FeedbackHud.gs drives them.
- Leaf hit effect: Particles/hit_leaf.toml ScaleMin/Max 0.05-0.10 -> 0.08-0.16.
- Sensitivity: new data file assets/Sensitivity/Default.toml + scripts/SensitivityData.gs (hip fire, ADS, 2X, 4X, 8X, fire-drag scale). Removed from CameraData, Cameras/Default.toml, ScopeData and Scopes/*.toml. Camera.gs reads SensitivityData. Values are about 40-50 % lower than before.
- Enemy / teammate AI (Enemy.gs): moves only along its facing (turn rate in deg/s, speed follows the alignment, no sideways slide, no strafing); patrol pauses; combat holds, then walks to a new firing spot; never fires at something it is not facing; human-like aim (trailing aim point, off-target start, settle time, scatter grows when moving / far / long burst, flinch on hit); reaction time randomised. Characters/enemy.toml + teammate.toml retuned (TurnSpeed is now degrees per second).
- Bullet.gs: damage dispatch by Character3D.IsPlayer; a warning is logged if a hit finds no PlayerMover / Enemy script. Enemy.gs logs "[Kill] <victim> eliminated by <killer>".
- Level: tools/gen_level.py fills World_Scene.xml with a natural level from res://Level/*.gltf (ground 320 x 320, groves, edge forest, boulder cover, stone path, undergrowth); colliders are estimates.
- Lighting: Environment.toml retuned (golden hour sun, cool fill, depth haze, filmic grade, vignette).

## fix46
- World_Scene.xml: removed the Peak house (@+id/peak and its mesh resource).
- MAX_MESHES 32 -> 96 (render/RenderAPI.h, world/WorldInternal.h): the log showed "MAX_MESHES / loadGLTF failed" - the level kit needs ~55 model slots, so the later props were not loaded.
- tools/gen_level.py: boulders and path stones use <MeshCollider3D/>; tree trunk capsules are bigger and taller (Pine r0.5 h8, CommonTree r0.75 h7, TwistedTree r0.65 h7, DeadTree r0.45 h6); decor without a collider is a plain <Mesh3D> node (still static-batched, no "no collider" warnings); edge forest 26 -> 16 trees.

## fix47
- ScriptBridge.cpp (debug-only per-script .gsrc writer): a script's closure now includes the file that DECLARES each type it names (Feedback in FeedbackHud.gs, EnemyState, AnimState, Lobby types): the 152 "Name not found" lines were this.
- view/View.cpp: a texture / vector style background now follows the view's alpha (SetAlpha(0) hid nothing: the hit marker was always drawn).
- Enemy.gs: retarget compares by name (the reaction delay was restarted by every re-pick); victim name captured in Awake + fallback in Feedback.Kill; two lines of sight (chest, head); gunfire within 35 m alerts a bot (hearing); rate-limited "[AI] ... blocked by '<node>'" diagnostic when a hostile within detection range is not seen.
- engine_config.toml [Render] animLod (default false) + animLodFull / Half / Low: the distance-based animation update rate is off and configurable (EngineSettings.h/.cpp, RuntimeState.cpp).
- CharacterBody.cpp: the [Block] diagnostic logs only real blocks (< 85 % of the move).

## fix48 (rendering)
- Rendering profiles: engine_config.toml [Render] profile = "low" | "balanced" | "high" + tables [ProfileLow/Balanced/High] (EngineSettings_applyProfile); Debug & Settings has a "Rendering profile" slider (0/1/2), "Target FPS" and "Dynamic resolution".
- GPU instancing for vegetation (render/Foliage.cpp): upright, uniformly scaled static nodes whose model has an alpha-tested material (or a nature-kit name) are no longer baked into the chunks; scene.vs gets aInstPos / aInstRot / uInstanced. Per-instance frustum / size / draw-limit culling, distance density (fullDistance -> minDensity), a simplified far model, drawn after the opaque chunks (separate from ordinary opaque geometry). Needs ES 3 or EXT/ANGLE_instanced_arrays, else it falls back to baking. [Foliage] in engine_config.toml.
- Vegetation shadows: small plants cast none; trees cast from coarse shadow-only chunks (StaticBatch.shadowOnly), and the shadow pass skips them in cascades wider than foliage.shadowMaxCascade (per-cascade caster culling).
- render.shadowFilterTaps (0 = a single bilinear tap).
- Frame pacing (render/FramePacing.cpp): a GL fence per frame limits the frames in flight (render.maxFramesInFlight, default 2): the input lag with vsync off. Dynamic resolution: the 3D scene scale follows the GPU load towards targetFps (min / max scale in [Render]).
- MAX_BATCHES 512 -> 768.
- Not done: per-object light selection (the scene shader has only 2 point lights: nothing to select), alpha-texture compression.

## fix49 (shader variants)
- scene.vs / scene.fs gain compile-time switches (NO_SKIN, NO_INSTANCING, WORLD_VERTICES, NO_SPEC, NO_FLAT, OPAQUE, ALPHA_FIRST); the full program (no defines) is unchanged.
- render/SceneVariants.cpp builds two lean variants of the same source:
  * SV_STATIC  (baked OPAQUE chunks): no skinning / instancing / model matrix / specular / flat-colour mode and NO discard (early depth rejection and hidden-surface removal stay on);
  * SV_FOLIAGE (alpha-tested chunks and the instanced vegetation): alpha test FIRST (a cut-out pixel never runs the shadow lookups or the lighting), no specular, no skinning, world-space vertices.
  A variant that fails to build falls back to the full program. engine_config.toml [Render] shaderVariants = false turns it all off.
- render/UniformMirror.h: glUniform* / glUseProgram are wrapped; what the full program receives (lighting, shadows, fog, samplers) is recorded and replayed onto a variant when it is made current (GL keeps uniforms per program).
- A chunk is "opaque" only when its texture is known to have no alpha channel (an ETC2 RGB8 upload, API_markTextureOpaque) and its material has no alpha cut; everything else keeps the alpha test.
- DrawCalls.cpp draws opaque chunks first (static variant), then alpha chunks (foliage variant), then the instanced vegetation, then the full program for everything else. ProfileBalanced: depthPrepass = false.
- The LOGI summary lines of Foliage / SceneVariants / FramePacing / EngineSettings are LOGW (RenderInternal.h compiles LOGI out), so they reach engine.log.

## Stage 4.7.1 — validation fix (audit test hung on Termux aarch64)
- GraphicsExtension::markLostState: pending-destroy removal is now one linear remove_if pass (was a per-item erase, quadratic under stateMtx_).
- tests/graphics/test_stage46_audit.cpp: resource thread throttled (50 us sleep instead of a bare yield loop = unbounded create flood on multi-core); watchdog prints main/resource iteration counters on failure.
- Root cause on ARM NOT reproduced (1-core x86 env). Unverified on device until validate_gfx_platform.sh is re-run.

## Stage 4.2 — NullBackend deterministic fault injection
- NullBackend: scripted one-shot faults (`addFault` / `failIn`: Fail, Throw, LoseContext, keyed by method and call index, validated), per-method call counters, thread-id recording, backend resource budget, lost-context window (calls tolerated until the host reports the loss). IGfxBackend / FramePlan / GraphicsExtension unchanged.
- New suite tests/graphics/test_stage42_faults.cpp (1571 checks): LoseContext at 11 entry points x 2 notification modes, ContextCreated/CreateTexture Fail, Throw at plan N, destroy while sealed, budgets, lock probe, thread recording, instance isolation, determinism. Mutation-checked.
- tests/run_graphics_matrix.sh: 7 suites, optional name filter. validate_gfx_platform.sh and run_host_tests.sh run the new suite.
- Docs: cpp/docs/GraphicsFaultInjection_4_2.md, cpp/docs/validation_termux_aarch64_4_7_1.md (preserved baseline), roadmap updated.

## Stage 5 — CPU-side UI recorder (extension/graphics/ui)
- New: shared/graphics/GfxUi.h (segment layout: UiVertex, UiCommand, UiSegmentPayload, uiSegmentWellFormed); extension/graphics/ui/{UiRecorderPorts.h, UiRecorder.h, ExtensionUiBinding.h} (header-only recorder implementing IUiRecorder; capacity 131,072 / 131,070 usable, overflow seal+submit, stable per-run layer sort, adjacent merging, clip/blend state commands with entry state, oversized triangle split/reject, rejected-command accounting, call-scoped segment storage, handle resolution + pins).
- GraphicsExtension: resolveUiTexture(); submitUiSegment refuses malformed segments before the backend. NullBackend: drawUi decodes/validates/deep-copies the segment. IGfxBackend, FramePlan, IUiRecorder, UiSegment unchanged. Legacy core/Batch untouched.
- Tests: tests/graphics/test_stage5_ui_recorder.cpp (36,866 checks incl. the 22 ported Batch cases and a randomized model comparison); tests/batch/test_ui_recorder_parity.cpp + tests/run_ui_parity_matrix.sh (real Batch.cpp vs recorder, 340 checks); fake_gl can capture uploads. run_graphics_matrix.sh: 8 suites. tools/gfx_ui_probe.cpp: build probe for the validator and the no-global-state guard. validate_gfx_platform.sh: new suite, parity, UI probe in the symbol scan, nan-scan covers subdirectories. Demo step 8 records UI through the recorder.
- Docs: cpp/docs/GraphicsUiRecorder_5.md. Source fingerprint (validator method, this tree): e2624a131886e778.
