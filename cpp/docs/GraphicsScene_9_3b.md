# Stage 9.3b: GL backend draws Shadow and Scene passes (unskinned)

Approved: D-1..D-7 (GraphicsScene_9_3_Design.md) + contract v5. Sources read: ShaderSource, SceneVariants, DrawCalls, ShadowPass, RenderInit (shadow targets), Renderer3D.h, WorldRender, the 16 shader files in assets/shaders. Verified only against the fake GLES2 and by tools; the real GL driver, ARM and Clang-on-device are unverified until your Termux run.

## Contract v5 (shared/graphics)
`DrawCmd::alphaCut` / `SubmittedDraw::alphaCut` (0..1, 0 = engine default 0.01; applies to every draw, legacy parity; out of range or NaN drops that draw) and `ShadowEnv::pcfRadius` (>= 0). NOTE: the current shaders do not declare `uShadowPCFRadius`, so pcfRadius has no effect today; the backend sets it when a program has the uniform (forward-compatible).

## Shaders
`tools/gen_gl_scene_shaders.py SHADER_DIR` writes `cpp/backend/gl/GlesSceneShaders.h` (scene, scene_static, scene_foliage, shadow; verbatim text, `#include` spliced exactly as cpp/render/ShaderSource.cpp). `tools/check_gl_scene_shader_parity.py [SHADER_DIR]` regenerates and compares (exit 3 = folder missing = SKIP). The validator step `gl.scene-shader-parity` uses `GFX_SHADER_DIR` (default `assets/shaders`).

## What execute(plan) does
- Saves the bound framebuffer + viewport, restores both at the end. Draws are only issued for plans with draws and a current context.
- **Shadow pass** (cascade c, needs env.shadow.enabled and cascade c active): lazily creates the cascade target (depth texture GL_DEPTH_COMPONENT/UNSIGNED_INT, NEAREST, CLAMP + RGBA colour, one FBO; legacy RenderInit.cpp), size clamped to the GPU limit (the uniform texel follows the real size); requires GL_OES_depth_texture, GL_ANGLE_depth_texture or GL_OES_packed_depth_stencil (legacy test). State: depth mask on, colour mask off, depth clear, depth test LEQUAL, front-face culling, polygon offset (1,1), shadow program, uMVP = cascade light VP * model. Target creation failure is remembered per size (no retry every frame) and counted.
- **Scene pass**: first scene pass of a plan clears depth. Depth test LEQUAL, back-face culling, CCW. Opaque phase: blending off, depth mask on. Alpha phase (`kMatPhaseAlpha`): SRC_ALPHA / ONE_MINUS_SRC_ALPHA with the depth mask off. **The legacy renderer has no blended scene phase** (it only alpha-tests), so this state is this backend's decision.
- **Variants** (when `BackendOptions::shaderVariants != 0`, legacy render.shaderVariants): modelIndex < 0 and no alpha test -> static; modelIndex < 0 with alpha test (flag or alphaCut > 0) -> foliage; else full. With 0 everything uses the full program. A variant that fails to build falls back to the full program (counted).
- **Per plan** (per program): camera, sun, ambient/hemisphere/ground tint/wrap, exposure, invGamma, fog, texLod, PBR, 2 point lights, shadow cascades: near = uLightVP / uShadowMap (unit 1), far = uLightVP2 / uShadowMap2 (unit 2), mid = uLightVP3 / uShadowMap3 (unit 3), bias, texel, On flags, centre, range, strength, ambient. A cascade is sampled when shadows are on, it is active and its target exists (the last rendered map is reused, as legacy does with shadow.updateEvery); otherwise strength is 0. Units 1..3 are unbound after the pass.
- **Per draw**: uMVP = viewProj * model, uModel, uAlphaCut, texture on unit 0 (an untextured draw uses a 1x1 white texture), vertex layout pos3@0 norm3@12 uv2@24 stride 32. uTint is (0,0,0,0) as legacy.
- **Not drawn (counted)**: kMatSkinned draws (`sceneSkinnedSkipped`, 9.3c), geometry/texture/model index/range not held (`sceneSkippedResource`, never drawn with another texture), program failed (`sceneSkippedNoProgram`), no env / shadows off for a shadow pass (`sceneSkippedNoEnv`), shadows unsupported or target failed (`shadowSkippedUnsupported`). All are also in `drawRequestsNotDrawn`.
- Instanced foliage, outline, sky, prepass, debug lines and post-processing are not part of 9.3.

## Fake GLES (tests/gl/fakes)
Added: FBOs (+ completeness, external host FBO names), depth textures, per-unit texture binding, depth mask/func, colour mask, cull face, front face, polygon offset, clear, glUniform1f/3f/4f/Matrix4fv, extension string, array uniforms keyed by base name. Each draw records the full state and a by-name uniform snapshot. New violation checks: rendering into a texture that is bound to a unit (feedback loop), clearing depth with the depth mask off, unknown FBO names.

## Tests
`tests/gl/test_stage93b_scene.cpp` (129 checks): opaque draw state/uniforms/attributes, product check of every uMVP, env upload and cascade mapping, variants and alpha cut, alpha phase state, depth clear once per plan, three shadow cascades (state, size, restore of host FBO/viewport/masks), reuse, recreate on size change, GPU clamp, no extension, incomplete FBO / FBO name failure / compile failure / link failure (no leak, no retry loop), all skip paths, context loss, full path under the real extension, no leaks after shutdown. `test_stage91_gles` teardown now expects the backend's white scene texture as the one survivor.

## Not verified / open
Real GL driver and ARM (your Termux run covers Clang/ARM on the fake only). Alpha-phase state and the default alpha cuts need a visual check on device. Skinning is 9.3c.

## Update (after the visual demo)
The alpha phase now writes the texture alpha: see `uAlphaOut` in assets/shaders/scene.frag and the end of GfxVisualDemo.md. The sentence above that the legacy renderer has no blended phase still holds; the blend state is this backend's decision.
