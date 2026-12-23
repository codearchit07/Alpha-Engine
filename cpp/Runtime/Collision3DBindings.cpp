// Runtime/Collision3DBindings.cpp
#include "Collision3DBindings.h"
bool  Collision3DBindings::GetHasCollider(Collision3D* self) { return self && self->hasCollider; }
SVec3 Collision3DBindings::GetRenderPosition(Collision3D* self) {
    if (!self) return SVec3();
    return SVec3(self->body.GetRenderPosition(TDWorld::getInterpolationAlpha()));
}
void Collision3DBindings::AddBox(Collision3D* self, const SVec3& size)    { if (self) TDWorld::addBoxCollider(self, size); }
void Collision3DBindings::AddSphere(Collision3D* self, float radius)      { if (self) TDWorld::addSphereCollider(self, radius); }
void Collision3DBindings::AddCapsule(Collision3D* self, float r, float h) { if (self) TDWorld::addCapsuleCollider(self, r, h); }
void Collision3DBindings::RemoveCollider(Collision3D* self)               { if (self) TDWorld::removeCollider(self); }
