// Runtime/TransformBindings.cpp
#include "TransformBindings.h"

SVec3 TransformBindings::GetPosition(TDWorld::Transform* self) { return self ? SVec3(self->position) : SVec3(); }
void  TransformBindings::SetPosition(TDWorld::Transform* self, const SVec3& v) { if (self) self->position = v; }
SVec3 TransformBindings::GetRotation(TDWorld::Transform* self) { return self ? SVec3(self->rotation) : SVec3(); }
void  TransformBindings::SetRotation(TDWorld::Transform* self, const SVec3& v) { if (self) self->rotation = v; }
SVec3 TransformBindings::GetScale   (TDWorld::Transform* self) { return self ? SVec3(self->scale) : SVec3(1, 1, 1); }
void  TransformBindings::SetScale   (TDWorld::Transform* self, const SVec3& v) { if (self) self->scale = v; }
void  TransformBindings::Translate  (TDWorld::Transform* self, const SVec3& d) { if (self) self->Translate(d); }
void  TransformBindings::Rotate     (TDWorld::Transform* self, const SVec3& d) {
    if (self) self->rotation = TDWorld::Vector3(self->rotation.x + d.x, self->rotation.y + d.y, self->rotation.z + d.z);
}
void  TransformBindings::LookAt     (TDWorld::Transform* self, const SVec3& t) { if (self) self->LookAt(t, false); }
SVec3 TransformBindings::Forward    (TDWorld::Transform* self) { return self ? SVec3(self->Forward()) : SVec3(0, 0, -1); }
SVec3 TransformBindings::Right      (TDWorld::Transform* self) { return self ? SVec3(self->Right())   : SVec3(1, 0, 0); }
SVec3 TransformBindings::Up         (TDWorld::Transform*)      { return SVec3(0, 1, 0); }
