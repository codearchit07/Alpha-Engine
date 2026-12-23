#pragma once
// Runtime/Collision3DBindings.h - `Collision3D : Mesh3D` (declaration: assets/api/Collision3D.gs): anything collidable.
#include "world/World.h"
#include "Vector3Bindings.h"
namespace Collision3DBindings {
    bool  GetHasCollider (Collision3D* self);
    SVec3 GetRenderPosition(Collision3D* self);   // interpolated position (what the renderer draws)
    void  AddBox         (Collision3D* self, const SVec3& size);
    void  AddSphere      (Collision3D* self, float radius);
    void  AddCapsule     (Collision3D* self, float radius, float height);
    void  RemoveCollider (Collision3D* self);
}
