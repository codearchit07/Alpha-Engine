#pragma once
// =============================================================================
// Runtime/ScriptAPI.h — how ENGINE code exposes functions to scripts.
// =============================================================================
// VM-free on purpose: no gs_*.h, no VM type appears here. Engine/game code
// registers what scripts may call using only plain C++ types; the bridge
// (ScriptBridge.cpp — the ONLY file that knows the VM) turns each registration
// into (a) a VM native handler and (b) the GScript `native class` declaration
// scripts compile against. One table, so C++ and .gs can never drift apart.
//
//   // engine side (e.g. ScriptBindings.cpp, or any game code, at startup):
//   using namespace ScriptAPI;
//   BindStatic("Debug", "log", Type::Void, {{Type::String, "msg"}},
//              [](Call& c){ LOGI("%s", c.GetString(0).c_str()); });
//   BindNodeMethod("getHealth", Type::Int, {},
//              [](Call& c){ c.ReturnInt(charHealth(c.Self())); });
//
//   // script side (auto-declared, no .gs to maintain):
//   Debug.log("hi");      int hp = node.getHealth();
//
// Adding an engine feature = one Bind*() call. Upgrading the VM never touches
// this file or any caller of it.
// =============================================================================
#include "ScriptBridge.h"
#include <functional>
#include <initializer_list>
#include <string>
#include <vector>

struct Node3D;

namespace ScriptAPI {

struct Vec3 { float x = 0, y = 0, z = 0; };

// Object = a node-backed script class other than Node3D itself (a typed VIEW such
// as Character3D / Mesh3D / StaticBody3D); `cls` on Param / retCls names it.
enum class Type { Void, Int, Float, Bool, String, Vec3, Node, Object, Any };
// Any = an untyped (`Object`) return: the native code decides what the Value is (a script instance,
// a node view, an array...). Used by the GetComponent plumbing; scripts see it through T GetComponent<T>().

struct Param { Type type; const char* name; const char* cls = nullptr; };

// One native call, as seen from engine code. Implemented by the bridge.
class Call {
public:
    virtual ~Call() = default;
    virtual int         ArgCount() const = 0;
    virtual int         GetInt   (int i) const = 0;
    virtual float       GetFloat (int i) const = 0;
    virtual bool        GetBool  (int i) const = 0;
    virtual std::string GetString(int i) const = 0;
    virtual Vec3        GetVec3  (int i) const = 0;
    virtual Node3D*     GetNode  (int i) const = 0;   // nullptr if script passed null (also for Object args)
    virtual Node3D*     Self     () const = 0;        // receiver of a BindNodeMethod call
    virtual void ReturnInt   (int v) = 0;
    virtual void ReturnFloat (float v) = 0;
    virtual void ReturnBool  (bool v) = 0;
    virtual void ReturnString(const std::string& v) = 0;
    virtual void ReturnVec3  (const Vec3& v) = 0;
    virtual void ReturnNode  (Node3D* n) = 0;          // nullptr -> script null
    virtual void ReturnObject(const char* scriptClass, Node3D* n) = 0;   // typed view of a node
    virtual void ReturnScript(ScriptHandle h) = 0;                       // a script instance (null if invalid)
    // arrays (GScript `T[]`): typed views of nodes / script instances
    virtual void ReturnObjects(const char* scriptClass, const std::vector<Node3D*>& nodes) = 0;
    virtual void ReturnScripts(const std::vector<ScriptHandle>& scripts) = 0;
};

using Fn = std::function<void(Call&)>;

// Static function on a script-visible class:  Cls.name(args)
void BindStatic(const char* cls, const char* name, Type ret,
                std::initializer_list<Param> params, Fn fn, const char* retCls = nullptr);
// Instance method on a node-backed script class (Self() is the node):
//   BindMethod("Character3D", "GetHealth", ...)   ->   c.GetHealth()
void BindMethod(const char* cls, const char* name, Type ret,
                std::initializer_list<Param> params, Fn fn, const char* retCls = nullptr);
// Shorthand for BindMethod("Node3D", ...):  node.name(args)
void BindNodeMethod(const char* name, Type ret,
                    std::initializer_list<Param> params, Fn fn, const char* retCls = nullptr);

// Component types for GetComponent<T>() / GetComponents<T>():
// registers `scriptClass` (a native view class such as Character3D) as something a node can HAVE.
// GetComponent<scriptClass>() returns the typed view of the first node (the caller's node first,
// then the scene) for which `has` is true.  Script classes (Foo.gs) need no registration.
using NodePredicate = std::function<bool(Node3D*)>;
void BindComponentType(const char* scriptClass, NodePredicate has);
const NodePredicate* ComponentPredicate(const std::string& scriptClass);   // nullptr if not a native component type

// ── read side, used only by the bridge ──────────────────────────────────────
struct Binding {
    std::string        cls;        // "Node3D" for node methods
    std::string        name;
    bool               isStatic;
    Type               ret;
    std::string        retCls;     // when ret == Object
    std::vector<Param> params;
    std::vector<std::string> paramNames;   // owned copies (Param::name / cls are literals)
    std::vector<std::string> paramCls;
    Fn                 fn;
};
const std::vector<Binding>& Bindings();
const char* TypeName(Type t);     // GScript spelling: int float bool cstring Vector3 Node3D void (Object: see decl)
void ClearBindings();             // tests / scene-independent re-registration

} // namespace ScriptAPI
