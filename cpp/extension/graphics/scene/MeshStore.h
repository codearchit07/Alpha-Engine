// extension/graphics/scene/MeshStore.h — per-instance CPU store of backend-neutral mesh descriptions (Stage 7).
// Owns a private copy of every mesh (geometry, parts, materials, bounds). No GPU object is created here: uploading is the backend's job
// (Stage 9). A MeshHandle is minted from a HandleTable bound to the owning graphics instance id: stale, foreign and null handles are rejected.
#pragma once
#include <cmath>
#include <cstdint>
#include <vector>
#include "extension/graphics/scene/SceneMath.h"
#include "extension/graphics/scene/SceneTypes.h"

namespace gfx { namespace scene {

enum class MeshFail : uint8_t { None, Empty, TooManyVertices, TooManyParts, TooManyMaterials, BadPart, BadMaterial, NonFinite, BadBounds, ForeignTexture, NoCapacity };

struct MeshStoreConfig { uint32_t maxMeshes = 1024; uint32_t maxVerticesPerMesh = 1u << 22; };
struct MeshResult { MeshHandle handle; MeshFail reason = MeshFail::None; };

struct MeshRecord {
    std::vector<SceneVertex> vertices;
    std::vector<MeshPartDesc> parts;
    std::vector<MaterialDesc> materials;
    float aabbMin[3] = {0, 0, 0}, aabbMax[3] = {0, 0, 0};
};

class MeshStore {
public:
    explicit MeshStore(InstanceId inst, const MeshStoreConfig& cfg = MeshStoreConfig())
        : cfg_(clamp(cfg)), meshes_(inst, kMaxGenerationMeshes, cfg_.maxMeshes) {}
    MeshStore(const MeshStore&) = delete;
    MeshStore& operator=(const MeshStore&) = delete;

    MeshResult createMesh(const MeshDesc& d) {
        MeshResult r;
        const MeshFail f = validate(d);
        if (f != MeshFail::None) { r.reason = f; ++rejected_; return r; }
        MeshRecord rec;
        rec.vertices = d.vertices; rec.parts = d.parts; rec.materials = d.materials;
        if (d.hasBounds) { for (int i = 0; i < 3; ++i) { rec.aabbMin[i] = d.aabbMin[i]; rec.aabbMax[i] = d.aabbMax[i]; } }
        else {
            const SceneVertex& v0 = d.vertices[0];
            rec.aabbMin[0] = rec.aabbMax[0] = v0.x; rec.aabbMin[1] = rec.aabbMax[1] = v0.y; rec.aabbMin[2] = rec.aabbMax[2] = v0.z;
            for (const SceneVertex& v : d.vertices) {
                const float p[3] = {v.x, v.y, v.z};
                for (int i = 0; i < 3; ++i) { if (p[i] < rec.aabbMin[i]) rec.aabbMin[i] = p[i]; if (p[i] > rec.aabbMax[i]) rec.aabbMax[i] = p[i]; }
            }
        }
        r.handle = meshes_.allocate(std::move(rec));
        if (!r.handle.valid()) { r.reason = MeshFail::NoCapacity; ++rejected_; }
        return r;
    }
    bool destroyMesh(MeshHandle h) { return meshes_.release(h); }
    const MeshRecord* get(MeshHandle h) const { return meshes_.get(h); }
    bool valid(MeshHandle h) const { return meshes_.check(h) == HandleCheck::Ok; }
    HandleCheck check(MeshHandle h) const { return meshes_.check(h); }
    size_t liveCount() const { return meshes_.liveCount(); }
    uint32_t rejectedCreates() const { return rejected_; }
    InstanceId instance() const { return meshes_.instance(); }

private:
    static constexpr uint32_t kMaxGenerationMeshes = 0xFFFFFu;
    static MeshStoreConfig clamp(MeshStoreConfig c) {
        if (c.maxMeshes < 1) c.maxMeshes = 1;
        if (c.maxMeshes > 0xFFFFFu) c.maxMeshes = 0xFFFFFu;
        if (c.maxVerticesPerMesh < 3) c.maxVerticesPerMesh = 3;
        return c;
    }
    MeshFail validate(const MeshDesc& d) const {
        if (d.vertices.empty()) return MeshFail::Empty;
        if (d.vertices.size() > cfg_.maxVerticesPerMesh) return MeshFail::TooManyVertices;
        if (d.parts.size() > size_t(kMaxMeshParts)) return MeshFail::TooManyParts;
        if (d.materials.size() > size_t(kMaxMeshMaterials)) return MeshFail::TooManyMaterials;
        const int64_t n = int64_t(d.vertices.size());
        for (const MeshPartDesc& p : d.parts) {
            if (p.start < 0 || p.count < 0 || int64_t(p.start) + int64_t(p.count) > n) return MeshFail::BadPart;
            if (p.material < -1 || p.material >= int(d.materials.size())) return MeshFail::BadPart;
        }
        for (const MaterialDesc& m : d.materials) {
            if (!allFinite(&m.alphaCut, 1) || m.alphaCut < 0.f) return MeshFail::BadMaterial;
            if (m.texture.valid() && m.texture.instance() != meshes_.instance()) return MeshFail::ForeignTexture;
        }
        if (!allFinite(&d.vertices[0].x, d.vertices.size() * 8)) return MeshFail::NonFinite;   // SceneVertex is 8 contiguous floats
        if (d.hasBounds) {
            if (!allFinite(d.aabbMin, 3) || !allFinite(d.aabbMax, 3)) return MeshFail::BadBounds;
            for (int i = 0; i < 3; ++i) if (d.aabbMin[i] > d.aabbMax[i]) return MeshFail::BadBounds;
        }
        return MeshFail::None;
    }
    MeshStoreConfig cfg_;
    HandleTable<MeshTag, MeshRecord> meshes_;
    uint32_t rejected_ = 0;
};

}}  // namespace gfx::scene
