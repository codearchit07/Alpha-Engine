# Stage 9.4: Sky as a regular pass (FramePlan v7)

## Shape
- `PassKind::Sky` is a pass like Shadow and Scene: a list of `DrawCmd`s in the plan. Nothing sky-specific is special-cased by the backend interface (`IGfxBackend` is unchanged, still 14 methods).
- The host provides: the dome mesh (any `PosNormalUv8` or `PosNormalUv8Skin8` geometry whose positions are view directions; non-indexed triangle list) and the equirect texture, both as ordinary handles; plain parameters in `SceneEnv::sky`.
- `SkyEnv`: `viewProj` (column-major; for an infinitely distant sky the host passes its view-projection with the view translation zeroed), `haze` 0..1, `sunSize` (cos of the disc edge, -1..1; >= 0.99999 = no disc), `sunGlow` >= 0. Sun direction/colour and fog colour are the existing `SceneEnv` fields.
- The backend owns the GPU side: the sky program (legacy `sky.vert/frag`, verbatim in `GlesSceneShaders.h`), uniform upload, vertex layout (position at offset 0, stride from the geometry's layout).

## Rules (submitPlan)
| Rule | Result |
|---|---|
| Sky pass with draws and no env | whole call rejected |
| `cascade != 0` on a Sky pass, or two Sky passes | whole call rejected |
| env: sky values not finite, `haze` outside 0..1, `sunSize` outside -1..1, `sunGlow` < 0 | whole call rejected (like any env violation) |
| sky draw with flags, a model matrix or an alpha cut | that draw dropped, `drawsDroppedData` |
| stale/foreign handle, geometry or texture not Ready, bad range | that draw dropped, as in every pass |
| empty Sky pass | accepted, no env needed |

## Backend behaviour
LEQUAL, depth write off, culling off, blend off; depth cleared once per plan if no earlier pass did. End state equals a Scene pass's (depth write on, culling on/back, blend off, nothing bound). Untextured draw -> the backend's 1x1 white texture; an unknown texture is never replaced by another. A sky program that fails to build is counted (`skySkippedNoProgram`, `sceneProgramFailures`) and not retried every frame; the Scene passes are unaffected.

## Pass order
The plan order is the draw order. Use Scene (opaque, alpha-tested) -> Sky -> Scene (blended): blended draws drawn before the sky would be overwritten where they do not write depth.

## Not covered yet
`renderScene` (scene collector + planner) does not emit Sky passes; `PipelineKind::Sky` renderables are not routed. The legacy engine integration (step c) calls `submitPlan`.

## Tests
tests/graphics/test_stage94_sky.cpp, tests/gl/test_stage94_sky_gl.cpp, tests/gl/test_gfx_demo.cpp (sky between opaque and glass).
