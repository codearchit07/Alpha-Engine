// Runtime/Mesh3DBindings.cpp
#include "Mesh3DBindings.h"
// Queued: the GL thread loads the mesh before the next frame it draws (scripts must not create GL objects). True = accepted.
bool Mesh3DBindings::LoadMesh(Mesh3D* self, const std::string& path) {
    if (!self || path.empty()) return false;
    TDWorld::requestLoadMesh(self, path.c_str());
    return true;
}
bool Mesh3DBindings::GetVisible(Mesh3D* self)                      { return self && self->visible; }
void Mesh3DBindings::SetVisible(Mesh3D* self, bool visible)        { if (self) self->visible = visible; }
SVec3 Mesh3DBindings::GetOutlineColor(Mesh3D* self) { return self ? SVec3(self->outlineRGB[0], self->outlineRGB[1], self->outlineRGB[2]) : SVec3(); }
void  Mesh3DBindings::SetOutlineColor(Mesh3D* self, const SVec3& c) {
    if (!self) return;
    self->outlineRGB[0] = c.x; self->outlineRGB[1] = c.y; self->outlineRGB[2] = c.z;
}
float Mesh3DBindings::GetOutlineWidth(Mesh3D* self) { return self ? self->outlineWidth : 0.f; }
void  Mesh3DBindings::SetOutlineWidth(Mesh3D* self, float metres) { if (self) self->outlineWidth = metres < 0.f ? 0.f : metres; }
