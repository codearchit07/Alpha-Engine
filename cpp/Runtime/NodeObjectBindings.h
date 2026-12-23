#pragma once
// Runtime/NodeObjectBindings.h - the functions GScript calls for `NodeObject` (declaration: assets/api/NodeObject.gs).
// NodeObject is the root of Node3D and View: name, activity, real type name. Everything else lives on the derived class.
#include <string>
#include "foundation/NodeObject.h"

namespace NodeObjectBindings {
    std::string GetName    (NodeObject* self);
    void        SetName    (NodeObject* self, const std::string& name);
    bool        GetActive  (NodeObject* self);
    void        SetActive  (NodeObject* self, bool active);
    std::string GetTypeName(NodeObject* self);
}
