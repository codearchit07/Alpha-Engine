# Optional scene utilities: isolation (decision D10a, Nov 30 2026)

Principle: the graphics module executes rendering instructions; it does not duplicate the engine's scene-management responsibilities.
The engine adapter builds passes itself and calls `submitPlan` (D9). The earlier stage 7/8 code that does culling, static batching, caster
selection, phase planning and plan lowering is kept as an optional reference utility and is isolated so that adapter work cannot start
depending on it by accident.

| Directory | Contents | Used by |
|---|---|---|
| `extension/graphics/scene/` | SceneStore, MeshStore, StaticBatcher, SceneCull, SceneCollector, SkinPrep, SceneMath, SceneTypes | tests only |
| `extension/graphics/render/` | ScenePlanner, RenderGraph, PlanLowering | tests only |

Guard (`tools/check_graphics_boundaries.py`, rule B7, self-tested in `tests/test_graphics_boundaries.py`):
1. No file under the C++ root outside those two directories may include them (core extension, backends, `app/`, engine modules, a future `engine/GfxAdapter`).
2. Files inside them may include only the standard library, `shared/graphics/*`, each other, same-directory headers and `extension/graphics/FiniteBits.h`.

To make rule 1 true for the core, the finite-value helper moved to the core: `extension/graphics/FiniteBits.h` (`gfx::allFiniteBits`);
`scene::allFinite` now forwards to it, so the scene tests are unchanged. `GraphicsExtension.cpp` no longer includes anything from `scene/`.

Nothing was deleted. Revisit after the engine adapter runs: keep, move out of `extension/graphics`, or remove together with the three tests.
