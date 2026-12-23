#include "extension/graphics/GraphicsInstance.h"
#include <cstdio>

namespace gfx {

namespace {
// A backend that implements another FramePlan version can never work with this extension: refuse before an id is consumed.
bool versionAccepted(const IGfxBackend& b, IHostLog* log) {
    const uint32_t v = b.planContractVersion();
    if (v == FramePlan::kContractVersion) return true;
    if (log) {
        char buf[112];
        std::snprintf(buf, sizeof buf, "graphics: backend implements FramePlan v%u, extension needs v%u: instance not created", unsigned(v), unsigned(FramePlan::kContractVersion));
        log->log(LogLevel::Error, buf);
    }
    return false;
}
}  // namespace

std::unique_ptr<GraphicsInstance> createGraphicsInstance(std::unique_ptr<IGfxBackend> backend, const GraphicsConfig& cfg,
                                                         InstanceIdAllocator& ids, IAssetSource* assets) {
    if (!backend || !versionAccepted(*backend, nullptr)) return nullptr;
    const InstanceId id = ids.next();
    if (id == 0) return nullptr;
    auto inst = std::make_unique<GraphicsInstance>();
    inst->id = id;
    inst->backend = std::move(backend);
    inst->extension = std::make_unique<GraphicsExtension>(id, *inst->backend, cfg, assets);
    return inst;
}

std::unique_ptr<GraphicsInstance> createGraphicsInstance(std::unique_ptr<IGfxBackend> backend, const GraphicsConfig& cfg,
                                                         InstanceIdAllocator& ids, const HostServices& host) {
    if (!backend || !versionAccepted(*backend, host.log)) return nullptr;
    const InstanceId id = ids.next();
    if (id == 0) return nullptr;
    auto inst = std::make_unique<GraphicsInstance>();
    inst->id = id;
    inst->backend = std::move(backend);
    inst->extension = std::make_unique<GraphicsExtension>(id, *inst->backend, cfg, host);
    return inst;
}

}  // namespace gfx
