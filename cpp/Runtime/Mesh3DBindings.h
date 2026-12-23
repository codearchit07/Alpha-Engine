#pragma once
// Runtime/Mesh3DBindings.h - `Mesh3D : Node3D` (declaration: assets/api/Mesh3D.gs). A node without a Mesh3D has no mesh.
#include <string>
#include "world/World.h"
#include "Vector3Bindings.h"
namespace Mesh3DBindings {
    bool LoadMesh  (Mesh3D* self, const std::string& path);
    bool GetVisible(Mesh3D* self);
    void SetVisible(Mesh3D* self, bool visible);
    SVec3 GetOutlineColor(Mesh3D* self);
    void  SetOutlineColor(Mesh3D* self, const SVec3& rgb);
    float GetOutlineWidth(Mesh3D* self);
    void  SetOutlineWidth(Mesh3D* self, float metres);
}
