// extension/graphics/scene/SceneStore.h — retained render proxies with snapshot semantics (Stage 7, design K-D1).
// The store is the single writer-side truth. commit() publishes an IMMUTABLE SceneSnapshot (a deep copy of the live proxies): everything
// committed before a preparation is in it, everything changed afterwards belongs to the next snapshot. Preparation (collector, batcher) only
// ever reads a snapshot, never the store, so later updates or destruction cannot change or invalidate work already in flight.
// One store per graphics instance; not thread-safe (the owner serialises access).
#pragma once
#include <cstdint>
#include <memory>
#include <vector>
#include "extension/graphics/scene/MeshStore.h"

namespace gfx { namespace scene {

enum class ProxyFail : uint8_t { None, BadMesh, NonFinite, BadScale, ForeignSkin, BadPose, NoCapacity, BadHandle };

struct SceneStoreConfig { uint32_t maxProxies = 4096; uint32_t maxBonesPerSkin = 72; };   // 72 = legacy Anim3D::MAX_BONES
struct ProxyResult { ProxyHandle handle; ProxyFail reason = ProxyFail::None; };

struct ProxyRecord {            // one entry of a snapshot
    ProxyHandle handle;
    ProxyDesc desc;
    std::vector<float> pose;    // boneCount column-major 4x4 skin matrices (empty = none)
};
struct SceneSnapshot {
    uint64_t version = 0;       // increases with every commit that changed something
    std::vector<ProxyRecord> proxies;   // live proxies in slot order (deterministic)
};

class SceneStore {
public:
    SceneStore(InstanceId inst, const MeshStore& meshes, const SceneStoreConfig& cfg = SceneStoreConfig())
        : meshes_(meshes), cfg_(clamp(cfg)), proxies_(inst, kMaxGen, cfg_.maxProxies) {}
    SceneStore(const SceneStore&) = delete;
    SceneStore& operator=(const SceneStore&) = delete;

    ProxyResult create(const ProxyDesc& d) {
        ProxyResult r; r.reason = validate(d);
        if (r.reason != ProxyFail::None) { ++rejected_; return r; }
        Rec rec; rec.desc = d;
        r.handle = proxies_.allocate(std::move(rec));
        if (!r.handle.valid()) { r.reason = ProxyFail::NoCapacity; ++rejected_; return r; }
        dirty_ = true; return r;
    }
    ProxyFail update(ProxyHandle h, const ProxyDesc& d) {
        Rec* r = proxies_.get(h);
        if (!r) { ++rejected_; return ProxyFail::BadHandle; }
        const ProxyFail f = validate(d);
        if (f != ProxyFail::None) { ++rejected_; return f; }
        if (d.skin != r->desc.skin) { r->pose.clear(); }       // a different skin invalidates the stored pose
        r->desc = d; dirty_ = true; return ProxyFail::None;
    }
    bool destroy(ProxyHandle h) { if (!proxies_.release(h)) { ++rejected_; return false; } dirty_ = true; return true; }
    // Replaces the skin pose: boneCount column-major 4x4 matrices (16 floats each). boneCount 0 clears it.
    ProxyFail setSkinPose(ProxyHandle h, const float* mats, uint32_t boneCount) {
        Rec* r = proxies_.get(h);
        if (!r) { ++rejected_; return ProxyFail::BadHandle; }
        if (boneCount > cfg_.maxBonesPerSkin || (boneCount > 0 && (!mats || !r->desc.skin.valid()))) { ++rejected_; return ProxyFail::BadPose; }
        if (boneCount > 0 && !allFinite(mats, size_t(boneCount) * 16)) { ++rejected_; return ProxyFail::NonFinite; }
        r->pose.assign(mats, mats + size_t(boneCount) * 16);
        dirty_ = true; return ProxyFail::None;
    }
    bool get(ProxyHandle h, ProxyDesc& out) const { const Rec* r = proxies_.get(h); if (!r) return false; out = r->desc; return true; }
    bool valid(ProxyHandle h) const { return proxies_.check(h) == HandleCheck::Ok; }
    size_t liveCount() const { return proxies_.liveCount(); }
    uint32_t rejectedOps() const { return rejected_; }

    // Publishes the current state. Unchanged since the last commit -> the SAME snapshot object is returned (cheap, identity-comparable).
    std::shared_ptr<const SceneSnapshot> commit() {
        if (!last_ || dirty_) {
            auto s = std::make_shared<SceneSnapshot>();
            s->version = ++version_;
            proxies_.forEach([&](ProxyHandle h, Rec& r) { ProxyRecord pr; pr.handle = h; pr.desc = r.desc; pr.pose = r.pose; s->proxies.push_back(std::move(pr)); });
            last_ = std::move(s); dirty_ = false;
        }
        return last_;
    }

private:
    static constexpr uint32_t kMaxGen = 0xFFFFFu;
    struct Rec { ProxyDesc desc; std::vector<float> pose; };
    static SceneStoreConfig clamp(SceneStoreConfig c) {
        if (c.maxProxies < 1) c.maxProxies = 1;
        if (c.maxProxies > 0xFFFFFu) c.maxProxies = 0xFFFFFu;
        if (c.maxBonesPerSkin < 1) c.maxBonesPerSkin = 1;
        return c;
    }
    ProxyFail validate(const ProxyDesc& d) const {
        if (!meshes_.valid(d.mesh)) return ProxyFail::BadMesh;
        if (d.skin.valid() && d.skin.instance() != proxies_.instance()) return ProxyFail::ForeignSkin;
        if (!allFinite(d.position, 3) || !allFinite(d.scale, 3) || !allFinite(&d.yawDeg, 1) || !allFinite(&d.rotXDeg, 1) || !allFinite(&d.rotZDeg, 1)) return ProxyFail::NonFinite;
        return ProxyFail::None;
    }
    const MeshStore& meshes_;
    SceneStoreConfig cfg_;
    HandleTable<ProxyTag, Rec> proxies_;
    std::shared_ptr<const SceneSnapshot> last_;
    uint64_t version_ = 0;
    bool dirty_ = false;
    uint32_t rejected_ = 0;
};

}}  // namespace gfx::scene
