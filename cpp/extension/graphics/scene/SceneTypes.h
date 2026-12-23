// extension/graphics/scene/SceneTypes.h — backend-neutral scene vocabulary (Stage 7). Data only; no GL, no engine types.
#pragma once
#include <cstdint>
#include <vector>
#include "shared/graphics/GfxHandle.h"

namespace gfx { namespace scene {

// Same layout as the legacy GPUVert (8 floats): position, normal, uv.
struct SceneVertex { float x = 0, y = 0, z = 0, nx = 0, ny = 0, nz = 0, u = 0, v = 0; };

static_assert(sizeof(SceneVertex) == 8 * sizeof(float), "SceneVertex must be 8 contiguous floats (layout == legacy GPUVert)");

constexpr int kMaxMeshParts = 64;      // legacy MAX_MESH_PARTS
constexpr int kMaxMeshMaterials = 32;  // legacy MAX_MESH_MATS

struct MaterialDesc {
    TextureHandle texture;             // null = untextured
    float alphaCut = 0.f;              // > 0: alpha-tested
    bool doubleSided = false;
    bool opaqueTexture = false;        // the texture is known to have no alpha channel (legacy API_isTextureOpaque)
};
struct MeshPartDesc { int start = 0, count = 0, material = -1; };   // triangle-list range into vertices; material -1 = none

struct MeshDesc {
    std::vector<SceneVertex> vertices;       // triangle list (copied by the store)
    std::vector<MeshPartDesc> parts;
    std::vector<MaterialDesc> materials;
    float aabbMin[3] = {0, 0, 0}, aabbMax[3] = {0, 0, 0};
    bool hasBounds = false;                  // false: computed from the vertices
};

// Retained scene object ("render proxy"). Handle type minted by SceneStore; the tag lives here, shared/graphics is untouched.
struct ProxyTag {};
using ProxyHandle = Handle<ProxyTag>;

struct ProxyDesc {
    MeshHandle mesh;
    float position[3] = {0, 0, 0};
    float yawDeg = 0, rotXDeg = 0, rotZDeg = 0;
    float scale[3] = {1, 1, 1};
    bool visible = true;
    bool isStatic = true;      // eligible for the static bake (legacy: not a character, no parent, no attachment)
    bool noBatch = false;      // legacy noBatch flag: never baked
    bool castsShadow = true;
    SkinHandle skin;           // non-null: skinned; the palette comes from setSkinPose
};

}}  // namespace gfx::scene
