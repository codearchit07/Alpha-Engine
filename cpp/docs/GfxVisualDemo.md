# Visual demo of the new graphics module (stage 9.2 - 9.3c on a real GL context)

A demo BUILD of the app: the game does not boot; the new module (GraphicsInstance + GlesBackend, nothing else) draws one test scene. It is for looking at the result on a device, because the host tests only prove the GL calls, not the picture.

## Build and run
```
GFXDEMO=1 ./buildA7.sh        # same pipeline as always; adds -DALPHA_GFX_DEMO, a normal build has none of the demo code
```
Install and start the app as usual. The Java splash is dismissed at once (`isCoreReady` returns true). Go back to the game with a normal `./buildA7.sh` (the flag change rebuilds everything, as any flag change does).
Files: `cpp/app/GfxDemoScene.h` (scene, GL-free), `cpp/app/GfxDemo.h/.cpp` (GL glue, empty without the flag), hooks in `cpp/app/AndroidEntry.cpp` (4 `#ifdef ALPHA_GFX_DEMO` blocks: include, `reinit`, `resize`, start of `render`), one line in `cpp/buildA7.sh`.

## What you should see
Pale blue-grey background (the legacy default fog colour, also the clear colour). Camera orbits a point at (0,1,0) once every ~25 s.
- **Ground**: 40 x 40 m green checker (0.5 m cells), repeating texture, drawn with world-space vertices.
- **Box** (left, spinning): checker texture; casts a moving shadow.
- **Skinned column** (right, 2 m): bends left/right (two bones, blended in the middle); its shadow bends too (skinned shadow draw).
- **Leaf** (behind the box): a green disc card; the corners are transparent (alpha test, cut 0.5): the ground must show through them; it is drawn from both sides as the camera orbits.
- **Glass** (in front): a blue panel in the alpha phase (after everything else, blending on, depth write off). It is TRANSLUCENT (about 43 %): the ground and shadows must show through it. This needed a one-uniform change in `assets/shaders/scene.frag` (see below).
- **Shadows**: three cascades (near 16 m, mid 40 m, far 120 m wide). The shadow bias is 0 in the demo (your request) to see whether the gap between an object and its shadow goes away. Look for: no gap between the box and its shadow, no striping on the ground (shadow acne: the risk of bias 0), soft but not noisy edges, no square cut-off near the edge of the near cascade.
Sun colour, ambient, exposure and fog are the legacy LightSystem.h defaults; shadow biases, hemisphere, surface values and the checker colours are DEMO values written in `buildEnv()` / `createResources()`; a picture that is a bit too dark/bright/foggy is not a bug by itself. Wrong geometry, missing shadows, holes, flicker or black screen are.

## The log lines (once per second; written with LOGW because the engine compiles LOGI out)
Where: `<base>/files/logs/engine.log` (e.g. `/storage/emulated/0/Android/data/com.alpha.naty/files/logs/engine.log`; the file is re-created on every start) and, before Log_init or when the file cannot be opened, logcat. Search for `gfxdemo:` and `gfxperf:`.
`gfxdemo: frames=.. badFrames=0 drawsAccepted=.. dropped(data=0) rendered=.. notDrawn=0 skinned(scene=N shadow=3N) shadowPasses=3N scenePasses=N skipped(res=0 prog=0 palette=0 skinUnavail=0 shadowUnsup=0 noEnv=0) progFail=0 glErr=0 skinOk=1 shadowOk=1`
Per frame the demo submits 14 draws (6 shadow, 5 opaque/alpha-tested scene, 1 sky, 2 blended glass): `rendered` grows by 14 per frame. The order is Scene (opaque) -> Sky -> Scene (alpha), so the glass is blended over the sky. Anything else tells you what the module skipped and why: `skinOk=0` = this GPU cannot hold the 216-vector bone array (the column then stays unbent/missing but everything else draws), `shadowOk=0` = no depth-texture extension (no shadows), `progFail>0` = a shader did not link (a `scene program log:` line follows with the driver text), `glErr>0` = a GL error during a pass. Please send those lines if anything looks wrong.

## What it does not show / verify
UI, sky, post-processing, instanced foliage and the legacy renderer are not involved. The host test (`tests/gl/test_gfx_demo.cpp`, 838 checks) runs this same scene and glue against the fake GLES2: meshes (winding, normals, weights), matrices, plan acceptance (nothing dropped), draw order and GL state per draw, palette animation, shadow targets, context loss, no leaks. The AndroidEntry hooks themselves are compiled only on your device build.

## Fixed after the first device run (screenshots)
The first run drew everything into a 512 x 512 corner (the size of the last shadow map): the backend did not restore the viewport after a shadow pass. Fixed in GlesBackend (the host viewport is restored after every shadow pass) and covered by checks on the viewport at scene-draw time. The ground was washed out to near white by bright albedo + sun + ambient; the checker is darker now.

## Fixed after the second device run (screenshots)
- **Ground showed one flat colour** (checker only visible as stripes at the far edge): scene textures were created with clamp-to-edge, so the ground's uv 0..10 all sampled the corner texel. `TextureDesc::wrapRepeat` (new, additive, default false = clamp for UI atlases) makes the backend use GL_REPEAT for power-of-two textures (non power-of-two stay clamped and are counted in `repeatSkippedNpot`). The demo's checker uses it.
- **Glass was opaque**: `scene.frag` always wrote alpha 1.0. Two edits in `assets/shaders/scene.frag` (included in the overlay): `uniform float uAlphaOut;` and the last line `gl_FragColor = vec4(applyFog(lit), mix(1.0, c.a, uAlphaOut));`. The uniform is 0 when unset, so the legacy renderer (which never sets it) behaves exactly as before. The backend sets it to 1 only for alpha-phase draws, blends colour with `glBlendFuncSeparate(SRC_ALPHA, ONE_MINUS_SRC_ALPHA, ZERO, ONE)` (destination alpha untouched, so a window with an alpha channel never turns see-through), and always uses the full program for alpha-phase draws.
- **Shadow gap**: demo biases are 0 now. If it is gone and there is no acne, the old biases were too large for this scene; the real default belongs in your shadow settings, not in the module.

## Performance line (added after the third run)
Once a second the demo also logs (search `gfxperf:`):
`gfxperf: fps=.. cpuMs/frame avg=.. max=.. (plan=.. execute=..) gpuDrainMs=..(glFinish sample) drawCalls/frame=13.0 (shadow=.. scene=.. total) frames=..`
- `fps` = frames per second by the frame time the engine hands to render() (what the screen actually gets, vsync included).
- `cpuMs/frame` = time this thread spends inside the demo's render() per frame (clear + plan building + the backend issuing its GL calls); `max` is the worst frame of that second. `plan` = building and submitting the plan, `execute` = endFrame + finishFrame (the backend's GL calls).
- `gpuDrainMs` = one sample per second: after the frame is issued the demo calls glFinish() and times how long it blocks, i.e. roughly how much GPU work was still pending. It is a sample, not an average, and drivers differ in what glFinish waits for; read it as an order of magnitude. (It is the only glFinish in the demo, once a second.)
- `drawCalls/frame` = shadow + scene `glDrawArrays` calls per frame (14 for this scene, sky included); the totals are since start.
These are numbers for the NEW module only: the demo build does not run the legacy renderer, so there is no side-by-side comparison yet. For one, the same scene would have to be drawn by the legacy path too (part of the engine-integration stage).

## Fixed after the fourth run
The first demo builds wrote NO log: the demo used LOGI, which `foundation/Log.h` compiles out (`#define LOGI(...) ((void)0)`). The demo now uses LOGW (kept, goes to files/logs/engine.log). A logcat of the first run showed the app starting and the GL surface 1640x720 but no demo lines, which is how this was found.
