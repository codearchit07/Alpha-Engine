# Stage 9.3c: GPU-skinned draws (contract v6)

Approved in D-3/D-7 of GraphicsScene_9_3_Design.md ("skinning is its own step"). Legacy sources: DrawCalls.cpp, MeshSkinning.cpp, ShadowPass.cpp, scene.vert / shadow.vert. Verified only against the fake GLES2; the real driver is unverified until your Termux run.

## Contract v6 (shared/graphics)
- `GeometryLayout::PosNormalUv8Skin8`: 16 floats per vertex = pos3, norm3, uv2, 4 bone indices (as floats), 4 bone weights (64 bytes; legacy SKIN_STRIDE_BYTES). `geometryVertexBytes()` knows it, so upload size checks, the extension and both backends handle it without further changes.
- A `kMatSkinned` draw must use that layout (an unskinned draw may use either). Its palette is whole bones (3 vec4 rows each): `paletteVecs % 3 == 0`, `0 < paletteVecs <= kMaxBoneVecs (216)`, inside the plan's palette.
- The extension drops a violating skinned draw (`drawsDroppedData`); NullBackend counts a violation for a hand-built plan that breaks the rule. `kContractVersion` 6.

## GlesBackend
- Skinning exists only in the full scene program and the shadow program. A skinned draw therefore always uses the full program, also with `shaderVariants != 0` and `modelIndex < 0`.
- Per skinned draw: `uSkinned = 1`, `uBones` = the draw's palette slice (`glUniform4fv`), `aJoints` (4 floats @32) and `aWeights` (4 floats @48) enabled, positions/normals/uvs read with stride 64. Unskinned draws switch `uSkinned` back to 0 and the two arrays off. The same in shadow passes (the caster is drawn in its pose). An unskinned draw of a skin mesh uses stride 64 too.
- **GPUs that cannot hold the 216-vector bone array** (legacy rule in RenderGlobals.cpp): if the full or shadow program fails to link, it is linked again with `GPU_BONE_VECS` shrunk to 3, `skinAvailable()` becomes false (reset on every new context) and skinned draws are skipped and counted; everything else still draws. The failed link is not an error (`sceneProgramFailures` is not incremented when the retry succeeds).
- Counted and not drawn: `sceneSkippedPalette` (range / whole bones / more than 216 / no palette), `sceneSkippedSkinUnavailable`, plus `sceneSkippedResource` for a skinned draw on plain geometry. All of them also raise `sceneSkinnedSkipped` and `drawRequestsNotDrawn`. Drawn: `sceneSkinnedDrawn`, `shadowSkinnedDrawn`.
- Joint indices inside the vertex data are not validated (the backend never reads vertex data): a bad index reads another bone's rows (GL clamps uniform array indices), as in legacy.

## Fake GLES
`glUniform4fv`, and a vertex uniform limit (`maxVertexUniformVectors`, default 1024): a vertex shader with `#define GPU_BONE_VECS N` fails to link when N + 64 exceeds it.

## Tests
`tests/gl/test_stage93c_skin.cpp` (92 checks): scene mix of skinned/unskinned draws on both layouts (uSkinned, attributes, strides, exact palette slices, 216 vectors), variants keep skinned on the full program, shadow skinned, all rejections counted, geometry layout mismatch at creation, shrunk-bone-array GPU + recovery on a new context, full path under the extension (3 dropped draws). `test_stage93a_env` +10 checks (NullBackend skin rules). `test_stage82b_submit` and `test_stage8_render` now use the skin layout and whole-bone palettes (their skinned draws would be dropped otherwise). Seven deliberate breakages of the backend were all caught.

## Not verified / open
Real GL driver and ARM; visual check of a skinned character and its shadow on device. The shrink rule relies on the driver failing to link (as legacy's does). Instanced foliage, sky, prepass, lines, post-processing are not part of 9.3.
