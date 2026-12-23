#pragma once
// Runtime/TransformBindings.h - the functions GScript calls for `Transform` (declaration: assets/api/Transform.gs).
// `self` is a node's own TDWorld::Transform (nodes are heap objects, so the pointer is stable).
#include "nodes/Transform.h"
#include "Vector3Bindings.h"

namespace TransformBindings {
    SVec3 GetPosition(TDWorld::Transform* self);
    void  SetPosition(TDWorld::Transform* self, const SVec3& value);
    SVec3 GetRotation(TDWorld::Transform* self);
    void  SetRotation(TDWorld::Transform* self, const SVec3& value);
    SVec3 GetScale   (TDWorld::Transform* self);
    void  SetScale   (TDWorld::Transform* self, const SVec3& value);
    void  Translate  (TDWorld::Transform* self, const SVec3& delta);
    void  Rotate     (TDWorld::Transform* self, const SVec3& eulerDeltaDeg);
    void  LookAt     (TDWorld::Transform* self, const SVec3& target);
    SVec3 Forward    (TDWorld::Transform* self);
    SVec3 Right      (TDWorld::Transform* self);
    SVec3 Up         (TDWorld::Transform* self);
}
