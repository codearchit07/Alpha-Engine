# Sky cost experiments (demo A/B, Nov 30 2026)

Measured so far (device, demo, `gfxab:` lines): drain mean off 9.47 ms, sky without procedural sun 16.99 ms, with sun 18.08 ms => the sky pass costs
about +7.5 ms per frame, the procedural sun about +1.1 ms. These experiments split the 7.5 ms. They change ONLY `assets/shaders/sky.frag` (the legacy
engine reads the same file, so always restore before building the game) and regenerate `GlesSceneShaders.h`; nothing else.

## Variants (tools/sky_experiments/)
| Variant | What it changes vs the legacy sky.frag | What its cost tells |
|---|---|---|
| (none) | verbatim legacy shader | baseline: nosun - off = 7.5 ms |
| `const` | constant colour: no trig, no fetch, no haze, no sun | the floor: geometry + depth test + fill + the pass itself |
| `notex` | trig and haze kept, texture fetch removed | cost without the dependent texture read |
| `approx` | polynomial atan2/asin (max error 1.2e-5 and 6.8e-5 rad = 0.0007 and 0.004 degrees, fp32 analysis) | the gain available from cheaper trig; not bit-identical to legacy |

Reading the numbers (use the `nosun` window cost, `base sky cost (nosun-off)` in the RESULT line): trig cost = notex - const - (what notex removes is only the fetch, so
fetch = baseline - notex; trig + haze = notex - const). If `const` is already about 7 ms the cost is fill/pass overhead, not the shader, and no shader change will help.

## Procedure (per variant, from the project root, about 4 minutes each)
1. `sh tools/sky_experiment.sh apply approx` (or notex / const)
2. `GFXDEMO=1 ./buildA7.sh`, run the demo for 30 s, send the `gfxab:` lines and the `gfxdemo: gl renderer=` line.
3. `sh tools/sky_experiment.sh restore` (always, before building the game); `sh tools/sky_experiment.sh status` says what is active.
If a variant fails to compile on the device, the demo shows `skySkippedNoProgram` > 0 and `progFail` > 0 and the sky windows look like the off windows.

## Results so far (device: Mali-G57, 1640x720, mediump fp16)
| Run | off | nosun | sun | sky cost (nosun-off) |
|---|---|---|---|---|
| verbatim shader | 9.47 | 16.99 | 18.08 | +7.52 ms, sun +1.09 ms |
| `const` variant | 9.61 | 16.28 | 16.38 | +6.67 ms, sun +0.10 ms |

The constant-colour shader removes trig, fetch, haze and sun, yet the pass still costs +6.67 ms: the shader accounts for only about 0.9 ms. `notex` and `approx`
therefore cannot recover the cost and are not worth running. The next A/B (stage 9.4e) separates two explanations:
- `clip-off` large: the pass, its draw, program switch or state changes cost the time even with zero fragments (a render-pass split or driver overhead).
- `full-clip` large with `quarter/full` near 0.25: the cost scales with covered area (fill, bandwidth, MSAA, early-Z behaviour); near 1.0 would point at something independent of area.
Run it with the `const` variant still applied (the shader is then not a factor) or with the original restored; both are informative.

## Fill-vs-pass run (device, `const` shader, drain samples every 6th frame)
off 9.30 ms, clip 9.45, quarter 16.89, full 16.36 (drain means). clip-off = +0.15 ms: the pass, its draw and the program cost nothing by themselves. full-clip = +6.91 ms and
quarter-clip = +7.44 ms (ratio 1.075): the cost appears as soon as the sky has fragments and does not depend on how many. Neither shader ALU (const = same) nor fill
rate (area-independent) nor pass overhead (clip) explains a constant +7 ms. A drain measured with glFinish on a vsync-paced pipeline can show a step like this
without the GPU doing that much more work, so stage 9.4f measures the GPU execution time directly (GL_EXT_disjoint_timer_query) and the frame rate without glFinish.
Decision rule for the next log: if `gpuMs` full-off is small (<1 ms) and fps is unchanged, the sky has no real cost on this device and the earlier +7 ms was a measurement
artifact; if `gpuMs` full-off is about 7 ms, the cost is real GPU time of the fragments and the next step is to find out why it does not scale with area.

## GPU timer run (device, no glFinish in the windows)
gpuMs off 9.53, quarter 16.53, full 16.64 (fps 59.7, 55.0, 54.3): the sky cost is real GPU time, about +7 ms, and it does not depend on the covered area. Next probes (stage 9.4g,
one run, six conditions): `first` (dome before the opaque scene), `tiny` (one small triangle), `last` (dome after the glass), `quad` (2 triangles, same fragments as the dome).
How to read them: tiny ~ full => any sky fragments trigger a fixed cost; quad << full => the dome geometry (triangle count/shape) matters, not the fragments; first << full =>
draw order / depth interaction with the opaque scene matters; last ~ full => order after the opaque scene does not matter. Legacy parity (skyboxEnabled toggle) is still the
check that says whether the legacy renderer pays the same cost.

## Probe run (stage 9.4g, device, six conditions, 3 s windows)
| Condition | GPU ms | fps | cost vs off |
|---|---|---|---|
| off | 9.85 | 60.0 | - |
| full (dome after opaque) | 17.01 | 51.8 | +7.17 |
| last (after glass) | 17.11 | 51.8 | +7.26 |
| quad (2 triangles, same fragments) | 16.86 | 53.0 | +7.02 |
| first (dome before opaque) | 12.38 | 60.0 | +2.53 |
| tiny (one small triangle in empty sky) | 9.80 | 60.0 | -0.05 |

Geometry does not matter (quad = dome). Draw order does: sky before the opaque scene saves about 4.6 ms and keeps 60 fps. Every expensive condition rasterizes sky fragments over pixels the
opaque scene already covers (depth-test failures); `first` and `tiny` have none. Consistent with the data, not proven. Correction: the earlier `quarter` condition covered the central 25% of the screen (mostly ground), not
a thin strip of sky as I first estimated. Possible next probes: a small triangle over the ground (all fragments fail), a large triangle inside the empty sky (all pass), a half dome drawn first (less fill than the full dome).
