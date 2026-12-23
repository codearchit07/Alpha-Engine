// Runtime/NodeObjectBindings.cpp
#include "NodeObjectBindings.h"

std::string NodeObjectBindings::GetName    (NodeObject* self)                      { return self ? self->GetName() : ""; }
void        NodeObjectBindings::SetName    (NodeObject* self, const std::string& n) { if (self) self->SetName(n.c_str()); }
// Active = false hides the object (a Node3D also switches its collider off and pauses its scripts); true restores it.
bool        NodeObjectBindings::GetActive  (NodeObject* self)                      { return self && self->IsActive(); }
void        NodeObjectBindings::SetActive  (NodeObject* self, bool active)         { if (self) self->SetActive(active); }
std::string NodeObjectBindings::GetTypeName(NodeObject* self)                      { return self ? self->type->name : ""; }
