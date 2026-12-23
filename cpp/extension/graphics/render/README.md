# OPTIONAL reference utility - not part of the graphics module's core path

This directory (with `extension/graphics/render/`) implements scene management: proxy store, mesh store, static batching, culling,
collection, caster selection. The graphics module executes rendering instructions; it does not own the engine's scene management
(decision D9/D10, Nov 30 2026). The engine decides what is visible, batched and ordered and hands finished passes to `submitPlan`.

Rules (enforced by `tools/check_graphics_boundaries.py`, rule B7):
- Nothing outside `scene/` and `render/` may include these headers: not `GraphicsExtension`, not a backend, not `app/`, not an engine module (e.g. `GfxAdapter`).
- These headers may include only the standard library, `shared/graphics/*`, each other and the core-owned `extension/graphics/FiniteBits.h`.
- Only tests use them today (`test_stage7_scene`, `test_stage8_render`, `test_stage82b_submit`).
