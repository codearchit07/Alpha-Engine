#pragma once
// Runtime/Node3DBindings.h - the functions GScript calls for the basic `Node3D` (declaration: assets/api/Node3D.gs).
// GetComponent<T>() / GetComponents<T>() are the two members that need the script bridge's call context; they are
// registered in ScriptBindings.cpp (ScriptAPI) and declared in Node3D.gs next to the rest.
#include <string>
#include "world/World.h"
#include "Vector3Bindings.h"

namespace Node3DBindings {
    int          GetId       (Node3D* self);
    TDWorld::Transform* GetTransform(Node3D* self);
    Node3D*      Parent      (Node3D* self);
    bool         GetInheritRotation(Node3D* self);
    void         SetInheritRotation(Node3D* self, bool v);
    SVec3        GetWorldPosition(Node3D* self);
    void         SetWorldPosition(Node3D* self, const SVec3& v);
    SVec3        GetVel(Node3D* self);
    void         SetVel(Node3D* self, const SVec3& v);
    SVec3        GetWorldRotation(Node3D* self);
    void         SetWorldRotation(Node3D* self, const SVec3& v);
    int          ChildCount  (Node3D* self);
    Node3D*      Child       (Node3D* self, int index);
    bool         AddScript   (Node3D* self, const std::string& file);
    int          SendMessage (Node3D* self, const std::string& method);
}
