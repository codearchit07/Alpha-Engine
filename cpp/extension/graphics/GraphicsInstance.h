// extension/graphics/GraphicsInstance.h — graphics-instance factory of the module. One GraphicsInstance is one independently
// owned graphics stack (extension + backend + resource tables + queues + frame plans); it is NOT tied to an EGL context and
// survives context loss. A host (any application) creates it; the engine's own composition root lives in app/ and uses it.
#pragma once
#include <memory>
#include "extension/graphics/GraphicsExtension.h"
#include "shared/graphics/HostServices.h"

namespace gfx {

class GraphicsInstance {
public:
    ~GraphicsInstance() { extension.reset(); backend.reset(); }   // extension first; neither issues GL here
    InstanceId id = 0;
    std::unique_ptr<IGfxBackend> backend;
    std::unique_ptr<GraphicsExtension> extension;
    IGraphicsService& service() { return *extension; }
    IGraphicsLifecycle& lifecycle() { return *extension; }
};

// Returns null when `backend` is null, implements another FramePlan version, or the id range is exhausted. `assets` may be null.
std::unique_ptr<GraphicsInstance> createGraphicsInstance(std::unique_ptr<IGfxBackend> backend, const GraphicsConfig& cfg,
                                                         InstanceIdAllocator& ids,   // host-owned; no process-wide default
                                                         IAssetSource* assets = nullptr);
// Host-service form. The host keeps `host` services alive until the instance is destroyed.
std::unique_ptr<GraphicsInstance> createGraphicsInstance(std::unique_ptr<IGfxBackend> backend, const GraphicsConfig& cfg,
                                                         InstanceIdAllocator& ids, const HostServices& host);

}  // namespace gfx
