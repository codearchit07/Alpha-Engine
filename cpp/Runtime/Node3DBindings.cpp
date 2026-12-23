// Runtime/Node3DBindings.cpp
#include "Node3DBindings.h"
#include "ScriptSystem.h"
#include "ScriptComponent.h"

int         Node3DBindings::GetId(Node3D* self)       { return self ? self->id : -1; }
TDWorld::Transform* Node3DBindings::GetTransform(Node3D* self) { return self ? &self->transform : nullptr; }

Node3D* Node3DBindings::Parent(Node3D* self) { return (self && self->parentId >= 0) ? TDWorld::findNodeById(self->parentId) : nullptr; }
bool  Node3DBindings::GetInheritRotation(Node3D* self) { return self && self->inheritRotation; }
void  Node3DBindings::SetInheritRotation(Node3D* self, bool v) { if (self) self->inheritRotation = v; }
SVec3 Node3DBindings::GetWorldPosition(Node3D* self) { return self ? SVec3(self->GetWorldPosition3D()) : SVec3(); }
SVec3 Node3DBindings::GetVel(Node3D* self) { return self ? SVec3(self->velocity) : SVec3(); }
void  Node3DBindings::SetVel(Node3D* self, const SVec3& v) {
    if (!self) return;
    if (Collision3D* c = as<Collision3D>(self)) TDWorld::rbSetVelocity(c, TDWorld::Vector3(v.x, v.y, v.z));   // a rigid body starts simulating
    else self->velocity = TDWorld::Vector3(v.x, v.y, v.z);
}
void  Node3DBindings::SetWorldPosition(Node3D* self, const SVec3& v) { if (self) self->SetWorldPosition3D(v); }
SVec3 Node3DBindings::GetWorldRotation(Node3D* self) { return self ? SVec3(self->GetWorldRotation3D()) : SVec3(); }
void  Node3DBindings::SetWorldRotation(Node3D* self, const SVec3& v) { if (self) self->SetWorldRotation3D(v); }
int Node3DBindings::ChildCount(Node3D* self) {
    if (!self) return 0;
    int n = 0;
    for (int i = 0; i < TDWorld::getNodeCount(); i++) { Node3D* k = TDWorld::getNodeAt(i); if (k && k != self && k->parentId == self->id) n++; }
    return n;
}
Node3D* Node3DBindings::Child(Node3D* self, int index) {
    if (!self) return nullptr;
    int n = 0;
    for (int i = 0; i < TDWorld::getNodeCount(); i++) {
        Node3D* k = TDWorld::getNodeAt(i);
        if (k && k != self && k->parentId == self->id && n++ == index) return k;
    }
    return nullptr;
}
bool Node3DBindings::AddScript(Node3D* self, const std::string& file) {
    if (!self) return false;
    return AddScriptComponent(self, file) != nullptr;
}
int Node3DBindings::SendMessage(Node3D* self, const std::string& method) {
    int ran = 0;
    if (self) for (TDWorld::ScriptComponent* sc : self->GetScriptComponents()) if (sc->SendMessage(method.c_str())) ran++;
    return ran;
}
