# Stage 8 part 2a — geometry upload (contract, NullBackend, extension tables)

Design: GraphicsUpload_8_2_Design.md (owner answered "go with your proposal" to D-1..D-7). This step is 8.2a only: no FramePlan change (still v2), no `submitPlan`, no plan embedding (8.2b).

## What exists now
- shared/graphics: `GeometryHandle` (same 24/20/20 scheme), `GeometryLayout::PosNormalUv8` (x y z nx ny nz u v, 32 B, triangle list, non-indexed), `GeometryDesc/GeometryBlock/GeometryPolicy`, `IGeometrySource` (re-bake on demand, U-5). `GraphicsConfig::retainedGeometryBudgetBytes` = 32 MiB, separate from textures (D-5; the default value is the implementer's choice, change it in one line).
- `IGfxBackend::createGeometry/destroyGeometry` (surface list updated). `IGraphicsService::createGeometry/destroyGeometry/geometryState`, `onGeometryFailed`, stats: retainedGeometryBytes, geometryBudgetBytes, rejectedGeometryBudget, liveGeometries, queuedGeometryRequests.
- Policies: Retained (copy kept, charged to the geometry budget, recreated after context loss), FromSource (provider called for every creation, never charged), Skip (copy dropped after the first creation, stays Lost after a loss). FromAsset is invalid. Vertex count must be a positive multiple of 3 and at most kGeometryMaxVertices.
- GraphicsExtension: `geometries_` table + `gqueue_` mirror the texture path (snapshot / execute unlocked / commit, orphan cleanup, destroy queue honouring `ResourcePins`, loss -> Lost, recreation in onSurfaceCreated after textures, shutdown release). Texture code is unchanged except one added call each in drainQueue, flushDestroyQueue, markLostState, onSurfaceCreated, onShutdown and stats.
- NullBackend: CreateGeometry/DestroyGeometry fault methods (Fail, LoseContext), `failGeometry`, deep-copied `geometries` records, wrong-kind destroy is a violation. Geometry and texture ids share one id space.

## Tests
tests/graphics/test_stage82_upload.cpp (130,716 checks): lifecycle, validation, budget, context loss (all three policies), failures and fault injection, orphan (destroy inside the provider), flushDestroyQueue, shutdown (both modes), cross-instance ids, recycled ids across kinds, 3 creator threads + GL thread (creators never touch the backend), and 12 randomized runs against an independent model. 8 defects injected into the extension were all caught; a flush-path defect was added and caught.

## Not covered / limits
- Pin deferral for geometry: ResourcePins is generic, but no public path pins a geometry id until plans carry geometry (8.2b). Only the drain/flush deferral code is shared and untested for geometry here.
- Skin attributes are not in the layout (SceneVertex has none); palettes travel with the plan in 8.2b.
- Clang, NDK, ARM64, real GL: not run.
