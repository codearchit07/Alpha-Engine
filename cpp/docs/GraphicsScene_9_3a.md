# Stage 9.3a: FramePlan v4, scene environment and shadow cascades (contract only, no GL)

Owner decisions: D-1..D-7 of GraphicsScene_9_3_Design.md approved ("go with your proposal"); shaders live in assets/shaders (used from 9.3b).

## What changed in the contract (shared/graphics)
- `FramePlan::kContractVersion` 3 -> 4. A v3 plan is refused by a v4 backend (backend declares its version, as before).
- New plain structs in FramePlan.h: `PointLightEnv`, `ShadowCascadeEnv`, `ShadowEnv`, `SceneEnv`; `kShadowCascades = 3`, `kShadowMaxMapSize = 8192`.
  `SceneEnv` = camera (viewProj column-major, position), sun (unit direction toward the sun, colour), ambient/hemisphere/ground tint/wrap, exposure + invGamma, fog, two point lights, texture-LOD and surface defaults, and the shadow block.
  `ShadowEnv` = enabled flag, three cascades (0 near, 1 mid, 2 far: light view-projection, square map size, bias, texel, active flag), range, centre, strength, ambient.
- `FramePlan` carries `hasEnv` + `env` by value. `PassPlan::cascade` says which cascade a Shadow pass renders; the light matrix lives ONCE, in `env.shadow.cascade[cascade]` (deviation from the design text, which put a copy on the pass: one source of truth, nothing to keep consistent).
- `PlanSubmission::env` (pointer, nullptr = none) and `SubmittedPass::cascade`. `LoweredPlan` has `env` + `hasEnv`; the caller sets it after lowering (the planner has no camera or lights).

## Rules (submitPlan; a violation rejects the whole call: `submitsRejected`, no scene work that frame)
- Env: every float finite; sun direction unit length (+-0.1%); exposure >= 0, invGamma > 0, fogDensity >= 0; point intensity >= 0 and radius > 0.
- Shadow block (only when `enabled`): enabled/active flags are 0 or 1; cascade 0 active; every ACTIVE cascade has mapSize 1..8192 and texel > 0; strength and ambient 0..1; range >= 0. Inactive cascades are not checked beyond finiteness.
- Passes: Scene pass has cascade 0; Scene or Shadow draws need an env; a Shadow pass needs `shadow.enabled`, its cascade < 3 and active; each cascade at most once per plan; empty passes need nothing.
- The env is copied at submit time and sealed into the plan; it never carries over to the next frame; a rejected submission leaves nothing staged.

## NullBackend
Records `hasEnv`/`env` per plan and a `passLog` (plan, pass, kind, cascade, draw count); counts a violation (`VIOLATION:plan-pass-env`) for a pass that breaks the rules above and skips it.

## Tests
New `tests/graphics/test_stage93a_env.cpp` (254 checks): acceptance + field fidelity, copy semantics, per-frame lifetime, 32 rejection cases (each isolated), inactive cascades, shadows off, all three cascades in any order, backend-side violations, v3 plan refusal.
Changed: stage82b (default env, version via the constant), stage8_render and stage91 (supply an env; stage91 version check 4).

## Not done (by design)
No GL, no shaders, no shadow targets (9.3b), no skinned layout (9.3c). Nothing reads the env yet except NullBackend.
