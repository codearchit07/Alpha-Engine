#pragma once
// =============================================================================
// Runtime/StructCodec.h - how the engine's C++ value types cross into G# `struct`s
// =============================================================================
// Vector3 / Bounds / PhysicsMaterial are declared as `struct`s in assets/api/*.gs: value types with their own storage (a
// StructObj whose slots are the fields), copied by the VM on assignment / pass / return. They are NOT wrapped C++ objects.
// So every native that takes or returns one converts here:
//     C++ SVec3  <->  script Vector3{X, Y, Z}
// Slot order comes from the program (RegInterp::hostStruct), looked up once per VM and cached; a struct the scripts do not
// declare is an error with a message that names it.
// Include this AFTER vm/gs_regbindings.h and BEFORE anything that instantiates marshalToValue / marshalFromValue.
// =============================================================================
#include "vm/gs_regbindings.h"
#include "Vector3Bindings.h"
#include "PhysicsBindings.h"

namespace structcodec {

template <int N>
struct Layout {
    RegInterp*              owner = nullptr;
    RegInterp::HostStruct   h;
    int                     slot[N];
};

template <int N>
inline Layout<N>& resolve(Layout<N>& l, const char* structName, const char* const (&fields)[N]) {
    RegInterp* vm = gs_regbindings_detail::activeInterp();
    if (!vm) throw std::runtime_error(std::string("struct '") + structName + "': no active VM");
    if (l.owner != vm) {
        l.h = vm->hostStruct(structName);
        if (!l.h.ok()) throw std::runtime_error(std::string("struct '") + structName + "' is not declared by the scripts (assets/api)");
        for (int i = 0; i < N; i++) {
            l.slot[i] = l.h.slot(fields[i]);
            if (l.slot[i] < 0) throw std::runtime_error(std::string("struct '") + structName + "' has no field '" + fields[i] + "'");
        }
        l.owner = vm;
    }
    return l;
}

inline StructObj* asStruct(const Value& v, const char* what) {
    if (v.type != VT::Struct || !v.obj) throw std::runtime_error(std::string("expected a ") + what + " struct");
    return static_cast<StructObj*>(v.obj);
}

inline Layout<3>& vec3Layout() {
    static Layout<3> l; static const char* const f[3] = {"X", "Y", "Z"};
    return resolve(l, "Vector3", f);
}
inline void vec3Fill(StructObj* o, const Layout<3>& k, const SVec3& v) {
    o->slots[k.slot[0]] = Value::fromFloat(v.x);
    o->slots[k.slot[1]] = Value::fromFloat(v.y);
    o->slots[k.slot[2]] = Value::fromFloat(v.z);
}
inline SVec3 vec3Read(const StructObj* o, const Layout<3>& k) {
    return SVec3((float)o->slots[k.slot[0]].toNumber(), (float)o->slots[k.slot[1]].toNumber(), (float)o->slots[k.slot[2]].toNumber());
}

inline Layout<2>& boundsLayout() {
    static Layout<2> l; static const char* const f[2] = {"Center", "Size"};
    return resolve(l, "Bounds", f);
}
inline Layout<2>& materialLayout() {
    static Layout<2> l; static const char* const f[2] = {"Friction", "Bounciness"};
    return resolve(l, "PhysicsMaterial", f);
}

} // namespace structcodec

template <> struct GSStructMarshal<SVec3> {
    static Value toValue(const SVec3& v) {
        auto& k = structcodec::vec3Layout();
        Value r = gs_regbindings_detail::activeInterp()->hostNewStruct(k.h);
        structcodec::vec3Fill(static_cast<StructObj*>(r.obj), k, v);
        return r;
    }
    static SVec3 fromValue(const Value& v) { return structcodec::vec3Read(structcodec::asStruct(v, "Vector3"), structcodec::vec3Layout()); }
};

template <> struct GSStructMarshal<SBounds> {
    static Value toValue(const SBounds& b) {
        auto& k = structcodec::boundsLayout(); auto& vk = structcodec::vec3Layout();
        Value r = gs_regbindings_detail::activeInterp()->hostNewStruct(k.h);
        StructObj* o = static_cast<StructObj*>(r.obj);
        // the zero Bounds already holds two zero Vector3 structs: fill them in place (no allocation, no GC in between)
        structcodec::vec3Fill(static_cast<StructObj*>(o->slots[k.slot[0]].obj), vk, b.c);
        structcodec::vec3Fill(static_cast<StructObj*>(o->slots[k.slot[1]].obj), vk, b.s);
        return r;
    }
    static SBounds fromValue(const Value& v) {
        auto& k = structcodec::boundsLayout(); auto& vk = structcodec::vec3Layout();
        StructObj* o = structcodec::asStruct(v, "Bounds");
        return SBounds(structcodec::vec3Read(static_cast<StructObj*>(o->slots[k.slot[0]].obj), vk),
                       structcodec::vec3Read(static_cast<StructObj*>(o->slots[k.slot[1]].obj), vk));
    }
};

template <> struct GSStructMarshal<SMaterial> {
    static Value toValue(const SMaterial& m) {
        auto& k = structcodec::materialLayout();
        Value r = gs_regbindings_detail::activeInterp()->hostNewStruct(k.h);
        StructObj* o = static_cast<StructObj*>(r.obj);
        o->slots[k.slot[0]] = Value::fromFloat(m.friction);
        o->slots[k.slot[1]] = Value::fromFloat(m.bounciness);
        return r;
    }
    static SMaterial fromValue(const Value& v) {
        auto& k = structcodec::materialLayout(); StructObj* o = structcodec::asStruct(v, "PhysicsMaterial");
        return SMaterial((float)o->slots[k.slot[0]].toNumber(), (float)o->slots[k.slot[1]].toNumber());
    }
};
