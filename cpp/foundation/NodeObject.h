#pragma once
// =============================================================================
// foundation/NodeObject.h - NodeObject: the root of everything a scene is made of (Unity's GameObject).
// =============================================================================
//
//   NodeObject
//     |- Node3D  (nodes/Nodes.h)   a node in the 3D world: Transform, hierarchy, mesh / collider / character ...
//     `- View    (view/View.h)     a node in the UI tree: layout, drawing, touch ...
//
// NodeObject is identity + activity + "what struct am I really": nothing 3D, nothing UI, no GL, no world.
// It sits in foundation/ so both nodes/ and view/ can derive from it without depending on each other.
// Scripts attach to a NodeObject (Stage 6: ScriptSystem still keys on Node3D*, see docs/NodeObject.md).
// =============================================================================

// Runtime type descriptor: one per struct, `base` links the chain (what `struct X : Y` says in C++).
struct NodeType {
    const char*     name;
    const NodeType* base;
    bool derivesFrom(const NodeType* t) const { for (const NodeType* p = this; p; p = p->base) if (p == t) return true; return false; }
};

#include <vector>
namespace TDWorld { class ScriptComponent; }

struct NodeObject {
    static inline const NodeType Type{"NodeObject", nullptr};
    const NodeType* type = &Type;          // the struct this object really is (set by the derived constructor)

    virtual ~NodeObject() = default;       // objects are deleted through a NodeObject*

    template<class T> bool is() const { return type->derivesFrom(&T::Type); }

    // Identity and activity, answered by each family (Node3D: name[] / inactive flag; View: id / visible).
    virtual const char* GetName()  const = 0;
    virtual void        SetName(const char* name) = 0;
    virtual bool        IsActive() const = 0;
    virtual void        SetActive(bool active) = 0;

    // The GScripts attached to this object (nullptr = none). Defined in Runtime/ScriptComponent.h.
    TDWorld::ScriptComponent* GetScriptComponent() const;                  // the first one (nullptr = none)
    std::vector<TDWorld::ScriptComponent*> GetScriptComponents() const;    // all of them, in attach order: one per script

protected:
    NodeObject() = default;
    explicit NodeObject(const NodeType* t) : type(t) {}
};

// Checked downcast from the root: the object as a T, or nullptr when it is not one (or n is null).
template<class T> inline T*       asObject(NodeObject* n)       { return n && n->is<T>() ? static_cast<T*>(n) : nullptr; }
template<class T> inline const T* asObject(const NodeObject* n) { return n && n->is<T>() ? static_cast<const T*>(n) : nullptr; }
