#include "ScriptAPI.h"
#include <map>

namespace ScriptAPI {

static std::vector<Binding>& reg() { static std::vector<Binding> v; return v; }

static void add(const char* cls, const char* name, bool isStatic, Type ret,
                std::initializer_list<Param> params, Fn fn, const char* retCls) {
    Binding nb;
    nb.cls = cls; nb.name = name; nb.isStatic = isStatic; nb.ret = ret;
    nb.retCls = retCls ? retCls : "";
    nb.params.assign(params);
    for (auto& p : params) { nb.paramNames.push_back(p.name); nb.paramCls.push_back(p.cls ? p.cls : ""); }
    nb.fn = std::move(fn);
    // Re-binding the same cls::name with the same parameter count replaces the old one (last wins), so game code can
    // override a built-in. A different parameter count is an OVERLOAD (Physics.Raycast(o, d, dist) and
    // Physics.Raycast(o, d, dist, mask)): both are kept and declared; the VM links natives by name, so their handlers
    // must tell the calls apart with Call::ArgCount().
    for (auto& b : reg())
        if (b.cls == nb.cls && b.name == nb.name && b.isStatic == nb.isStatic && b.params.size() == nb.params.size()) { b = std::move(nb); return; }
    reg().push_back(std::move(nb));
}

void BindStatic(const char* cls, const char* name, Type ret, std::initializer_list<Param> params, Fn fn, const char* retCls) {
    add(cls, name, true, ret, params, std::move(fn), retCls);
}
void BindMethod(const char* cls, const char* name, Type ret, std::initializer_list<Param> params, Fn fn, const char* retCls) {
    add(cls, name, false, ret, params, std::move(fn), retCls);
}
void BindNodeMethod(const char* name, Type ret, std::initializer_list<Param> params, Fn fn, const char* retCls) {
    add("Node3D", name, false, ret, params, std::move(fn), retCls);
}
const std::vector<Binding>& Bindings() { return reg(); }

void ClearBindings() { reg().clear(); }

const char* TypeName(Type t) {
    switch (t) {
        case Type::Void:   return "void";
        case Type::Int:    return "int";
        case Type::Float:  return "float";
        case Type::Bool:   return "bool";
        case Type::String: return "cstring";
        case Type::Vec3:   return "Vector3";
        case Type::Node:   return "Node3D";
        case Type::Any:    return "Object";
        case Type::Object: return "Node3D";   // overridden by retCls / paramCls in the declaration
    }
    return "void";
}

} // namespace ScriptAPI

namespace ScriptAPI {
static std::map<std::string, NodePredicate>& componentTypes() { static std::map<std::string, NodePredicate> m; return m; }
void BindComponentType(const char* scriptClass, NodePredicate has) { componentTypes()[scriptClass] = std::move(has); }
const NodePredicate* ComponentPredicate(const std::string& scriptClass) {
    auto it = componentTypes().find(scriptClass);
    return it == componentTypes().end() ? nullptr : &it->second;
}
} // namespace ScriptAPI
