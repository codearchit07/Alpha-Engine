
#pragma once
#include "gs_regir.h"
#include "gs_reginterp.h"
#include "gs_types.h"
#include <functional>
#include <optional>
#include <type_traits>
#include <typeindex>
#include <cstdint>

enum class Operator { Add, Sub, Multiply, Divide, Modulo, Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual };

inline const char* operatorSuffix(Operator op) {
    switch (op) {
        case Operator::Add: return "Add";           case Operator::Sub: return "Sub";
        case Operator::Multiply: return "Mul";      case Operator::Divide: return "Div";
        case Operator::Modulo: return "Mod";        case Operator::Equal: return "Eq";
        case Operator::NotEqual: return "Ne";       case Operator::Less: return "Lt";
        case Operator::LessEqual: return "Le";      case Operator::Greater: return "Gt";
        default: return "Ge";
    }
}

struct MethodDecl {
    string name;
    string signature;
};
inline MethodDecl dec_Method(string name, string signature) {
    return MethodDecl{move(name), move(signature)};
}

template <typename T> struct GSMarshal;

template <> struct GSMarshal<int> {
    static int fromValue(const Value& v) { return (int)v.toNumber(); }
    static Value toValue(int v) { return Value::fromInt((int32_t)v); }
};
template <> struct GSMarshal<int64_t> {
    static int64_t fromValue(const Value& v) { return (int64_t)v.toNumber(); }
    static Value toValue(int64_t v) { return Value::fromInt(v); }
};
template <> struct GSMarshal<float> {
    static float fromValue(const Value& v) { return (float)v.toNumber(); }
    static Value toValue(float v) { return Value::fromFloat(v); }
};
template <> struct GSMarshal<double> {
    static double fromValue(const Value& v) { return v.toNumber(); }
    static Value toValue(double v) { return Value::fromDouble(v); }
};
template <> struct GSMarshal<bool> {
    static bool fromValue(const Value& v) { return v.isTruthy(); }
    static Value toValue(bool v) { return Value::fromBool(v); }
};
template <> struct GSMarshal<string> {
    // RegInterp::toDisplayString, not v.toString() — Value::toString()
    // is a generic, type-agnostic debug label ("<object>" etc.) for
    // anything it doesn't specifically know how to render, and native
    // binding code needs the ACTUAL string content, not a placeholder.
    // toDisplayString is also what this VM already routes ordinary
    // `+`/`==` on strings through, so this stays correct even if some
    // other code path ever hands back a value toString() wouldn't
    // otherwise recognize.
    static string fromValue(const Value& v) { return RegInterp::toDisplayString(v); }
    static Value toValue(const string& v) { return Value::fromStr(v); }
};
template <> struct GSMarshal<Value> {
    static Value fromValue(const Value& v) { return v; }
    static Value toValue(const Value& v) { return v; }
};

namespace gs_regbindings_detail {

template <typename T>
constexpr bool is_primitive_marshaled_v =
    std::is_same_v<T,int> || std::is_same_v<T,int64_t> || std::is_same_v<T,float> ||
    std::is_same_v<T,double> || std::is_same_v<T,bool> || std::is_same_v<T,string> ||
    std::is_same_v<T,Value>;

inline unordered_map<std::type_index, string>& nativeTypeNames() {
    static unordered_map<std::type_index, string> m; return m;
}
template <typename T>
const string& nativeTypeName() {
    auto it = nativeTypeNames().find(std::type_index(typeid(T)));
    if (it == nativeTypeNames().end())
        throw runtime_error(string("Native binding: type '") + typeid(T).name()
                            + "' was used before Class::bindClass/bindStruct/bindEnum registered it");
    return it->second;
}

// Class::bindDynamicType<T>: lets a native base type report the class a pointer REALLY is (a Node3D* that is a
// Mesh3D / Character3D ...), so a script receives the most derived view. Keyed by the static pointee type.
inline unordered_map<std::type_index, std::function<const char*(const void*)>>& dynamicNamers() {
    static unordered_map<std::type_index, std::function<const char*(const void*)>> m; return m;
}

inline GC*& activeGC() { static GC* gc = nullptr; return gc; }
// The VM currently applying Class:: bindings — set once, in applyTo.
// Lets a bound method body invoke a script-side callback it was handed
// earlier via RegInterp::invokeCallable, without threading a VM
// reference through every native class by hand — see
// invokeScriptCallback below and the EngineEntity::onDamage example in
// binding/demo.cpp.
inline RegInterp*& activeInterp() { static RegInterp* interp = nullptr; return interp; }

}

// Invokes a GScript lambda/delegate Value from inside a bound native
// method body (e.g. one stored earlier from a setOnX(DelegateType cb)
// call). Requires Class::applyTo(vm) to have run first. Throws the same
// way RegInterp::invokeCallable does if `callback` isn't actually
// callable — including if it's Value::null_v() (no callback set), so
// check for that yourself first if "no callback" is a valid state.
inline Value invokeScriptCallback(const Value& callback, vector<Value> args) {
    RegInterp* vm = gs_regbindings_detail::activeInterp();
    if (!vm) throw runtime_error("Native binding: no active VM to invoke a callback through "
                                 "(Class::applyTo hasn't run yet?)");
    return vm->invokeCallable(callback, move(args));
}

template <typename T>
Value wrapNative(GC& gc, const string& className, shared_ptr<T> obj) {
    StructObj* s = gc.make<StructObj>();
    s->typeName = className;
    s->nativePayload = std::static_pointer_cast<void>(obj);
    s->storage = StorageType::VM;
    Value v; v.type = VT::Struct; v.obj = s;
    return v;
}
template <typename T>
Value wrapNative(const string& className, shared_ptr<T> obj) {
    GC* gc = gs_regbindings_detail::activeGC();
    if (!gc) throw runtime_error("Native binding: no active RegInterp/GC to allocate '" + className + "'");
    return wrapNative<T>(*gc, className, move(obj));
}
template <typename T>
Value wrapNative(shared_ptr<T> obj) {
    return wrapNative<T>(gs_regbindings_detail::nativeTypeName<T>(), move(obj));
}

// Wraps a RAW pointer into memory the VM does not own — the game
// engine (or whatever embeds this VM) keeps the object alive, and
// nothing on the script side ever frees or moves it. The GC still
// collects the returned StructObj *wrapper* like any other garbage
// script value once it's unreachable, but that only drops a script-
// visible handle; it never touches the pointee. Use this for
// long-lived, engine-owned objects (a GameObject/entity/component
// store, say) that script code should be able to call methods on
// and read/write fields of, exactly as if it were a normal bound
// instance — see Class::bindMethod/bindField, which dispatch the
// same way regardless of which of wrapNative/wrapNativeRef produced
// the receiver (see StructObj::hasNativePayload()).
//
// If the native object is destroyed by the host while script code
// still holds a handle to it, later calls through that handle are a
// use-after-free — same contract as any other borrowed pointer
// crossing an FFI boundary. Prefer wrapNative (owning) unless you
// specifically need the engine to keep owning the object.
template <typename T>
Value wrapNativeRef(GC& gc, const string& className, T* obj) {
    StructObj* s = gc.make<StructObj>();
    s->typeName = className;
    s->nativeRef = obj;
    s->storage = StorageType::Native;
    Value v; v.type = VT::Struct; v.obj = s;
    return v;
}
template <typename T>
Value wrapNativeRef(const string& className, T* obj) {
    GC* gc = gs_regbindings_detail::activeGC();
    if (!gc) throw runtime_error("Native binding: no active RegInterp/GC to allocate '" + className + "'");
    return wrapNativeRef<T>(*gc, className, obj);
}
template <typename T>
Value wrapNativeRef(T* obj) {
    return wrapNativeRef<T>(gs_regbindings_detail::nativeTypeName<T>(), obj);
}
// Same, but the script-side class is the pointee's REAL type when a Class::bindDynamicType<T> namer knows it.
template <typename T>
Value wrapNativeRefDyn(T* obj) {
    auto& m = gs_regbindings_detail::dynamicNamers();
    auto it = m.find(std::type_index(typeid(T)));
    if (it != m.end()) if (const char* n = it->second(obj)) return wrapNativeRef<T>(string(n), obj);
    return wrapNativeRef<T>(obj);
}

template <typename T>
T* unwrapNative(const Value& v) {
    if (v.type != VT::Struct || !v.obj)
        throw runtime_error("Native binding: expected a native '" + gs_regbindings_detail::nativeTypeName<T>()
                            + "' object, got a non-object value");
    auto* s = static_cast<StructObj*>(v.obj);
    if (s->storage == StorageType::Native) {
        if (!s->nativeRef)
            throw runtime_error("Native binding: '" + s->typeName + "' instance has a null native reference");
        return static_cast<T*>(s->nativeRef);
    }
    if (!s->nativePayload)
        throw runtime_error("Native binding: '" + s->typeName + "' instance has no native payload "
                            "(was it constructed by GScript 'new' instead of a bound native constructor?)");
    return static_cast<T*>(s->nativePayload.get());
}

// ENGINE PATCH: a C++ type that scripts see as a G# `struct` (Vector3 ...) specialises GSStructMarshal<T> with
//     static Value toValue(const T&);   static T fromValue(const Value&);
// (see Runtime/StructCodec.h). marshalToValue / marshalFromValue then convert by value instead of wrapping a native object.
template <typename T, typename = void> struct GSStructMarshal;
namespace gs_regbindings_detail {
template <typename T, typename = void> struct has_struct_marshal : std::false_type {};
template <typename T> struct has_struct_marshal<T, std::void_t<decltype(sizeof(GSStructMarshal<T>))>> : std::true_type {};
template <typename T> constexpr bool has_struct_marshal_v = has_struct_marshal<std::decay_t<T>>::value;
}

template <typename T>
Value marshalToValue(const T& v) {
    if constexpr (gs_regbindings_detail::is_primitive_marshaled_v<T>) return GSMarshal<T>::toValue(v);
    else if constexpr (gs_regbindings_detail::has_struct_marshal_v<T>) return GSStructMarshal<std::decay_t<T>>::toValue(v);
    else if constexpr (std::is_pointer_v<T>) {
        using Pointee = std::remove_cv_t<std::remove_pointer_t<T>>;
        return v ? wrapNativeRefDyn<Pointee>(const_cast<Pointee*>(v)) : Value::null_v();   // engine-owned: a reference, never a copy
    }
    else if constexpr (std::is_enum_v<T>) return Value::fromInt((int64_t)v);
    else return wrapNative<T>(std::make_shared<T>(v));
}
template <typename T>
T marshalFromValue(const Value& v) {
    if constexpr (gs_regbindings_detail::is_primitive_marshaled_v<T>) return GSMarshal<T>::fromValue(v);
    else if constexpr (gs_regbindings_detail::has_struct_marshal_v<T>) return GSStructMarshal<std::decay_t<T>>::fromValue(v);
    else if constexpr (std::is_pointer_v<T>) {
        using Pointee = std::remove_cv_t<std::remove_pointer_t<T>>;
        if (v.type == VT::Null) return nullptr;
        return unwrapNative<Pointee>(v);
    }
    else if constexpr (std::is_enum_v<T>) return (T)(int64_t)v.toNumber();
    else return *unwrapNative<std::decay_t<T>>(v);
}

// Wraps a GScript delegate Value into a real std::function<void(Args...)>
// so it can be stored in an ordinary C++ callback field/slot (a
// std::function member, an event-subscriber list, whatever the class
// already uses) and invoked later from wherever that field normally
// gets called from — not just from inside a bound method body the way
// invokeScriptCallback is. Pass the field/setter's Args exactly (the
// same types the C++ callback signature already uses, e.g. <float,
// float> for a `std::function<void(float,float)> onTouchDown`) — each
// gets marshalToValue'd before the script call. Returns an empty
// std::function (falsy, calling it is a no-op the caller doesn't need
// to guard) for Value::null_v(), so "no callback set" round-trips
// naturally through the same field GScript never touches.
template <typename... Args>
std::function<void(Args...)> makeCallbackThunk(Value cb) {
    if (cb.type == VT::Null) return nullptr;
    return [cb](Args... args) {
        invokeScriptCallback(cb, vector<Value>{marshalToValue(args)...});
    };
}

class Class {
public:
    template <typename T>
    static void bindClass(const string& name) {
        gs_regbindings_detail::nativeTypeNames()[std::type_index(typeid(T))] = name;
        classQueue().push_back({name, false});
    }
    template <typename T>
    static void bindStruct(const string& name) {
        gs_regbindings_detail::nativeTypeNames()[std::type_index(typeid(T))] = name;
        classQueue().push_back({name, true});
    }

    template <typename T, typename... Args>
    static void bindConstructor(const string& ) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        int arity = (int)sizeof...(Args);
        ctorQueue().push_back({className, arity,
            [](vector<Value>& args) -> Value {
                StructObj* self = static_cast<StructObj*>(args[0].obj);
                self->nativePayload = makeNative<T, Args...>(args, std::index_sequence_for<Args...>{});
                return Value::null_v();
            }});
    }

    template <typename T, typename FieldT>
    static void bindField(const string& fieldName, FieldT T::*field) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        fieldQueue().push_back({
            className, fieldName,
            [field](vector<Value>& args) -> Value {
                T* self = unwrapNative<T>(args[0]);
                return marshalToValue(self->*field);
            },
            [field](vector<Value>& args) -> Value {
                T* self = unwrapNative<T>(args[0]);
                self->*field = marshalFromValue<FieldT>(args[1]);
                return Value::null_v();
            }
        });
    }

    template <typename T, typename Ret, typename... Args>
    static void bindMethod(const MethodDecl& decl, Ret (T::*fn)(Args...)) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        methodQueue().push_back({className, decl.name, makeMethodHandler<T, Ret, Args...>(fn)});
    }
    template <typename T, typename Ret, typename... Args>
    static void bindMethod(const MethodDecl& decl, Ret (T::*fn)(Args...) const) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        methodQueue().push_back({className, decl.name, makeConstMethodHandler<T, Ret, Args...>(fn)});
    }

    template <typename T, typename Ret, typename Arg>
    static void bindOperator(Operator op, Ret (T::*fn)(Arg) const) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        operatorQueue().push_back({className, operatorSuffix(op),
            [fn](vector<Value>& args) -> Value {
                const T* self = unwrapNative<T>(args[0]);
                return marshalToValue((self->*fn)(marshalFromValue<std::decay_t<Arg>>(args[1])));
            }});
    }

    template <typename T, typename PropType>
    static void bindProperty(const string& propName,
                              PropType (T::*getter)() const,
                              void (T::*setter)(const PropType&) = nullptr) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        methodQueue().push_back({className, "get_" + propName,
            [getter](vector<Value>& args) -> Value {
                const T* self = unwrapNative<T>(args[0]);
                return marshalToValue((self->*getter)());
            }});
        if (setter) {
            methodQueue().push_back({className, "set_" + propName,
                [setter](vector<Value>& args) -> Value {
                    T* self = unwrapNative<T>(args[0]);
                    (self->*setter)(marshalFromValue<std::decay_t<PropType>>(args[1]));
                    return Value::null_v();
                }});
        }
    }
    template <typename T, typename PropType>
    static void bindProperty(const string& propName,
                              PropType (T::*getter)() const,
                              void (T::*setter)(PropType)) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        methodQueue().push_back({className, "get_" + propName,
            [getter](vector<Value>& args) -> Value {
                const T* self = unwrapNative<T>(args[0]);
                return marshalToValue((self->*getter)());
            }});
        methodQueue().push_back({className, "set_" + propName,
            [setter](vector<Value>& args) -> Value {
                T* self = unwrapNative<T>(args[0]);
                (self->*setter)(marshalFromValue<std::decay_t<PropType>>(args[1]));
                return Value::null_v();
            }});
    }

    // Free-function bindings (the Runtime/<Type>Bindings.h style): the script calls plain functions that take the
    // native object as their first argument, so the engine class itself needs no script-facing members and every
    // function can validate `self` before touching it.
    //     Class::bindProperty<Transform, Vector3f>("Position", &TransformBindings::GetPosition, &TransformBindings::SetPosition);
    template <typename T, typename PropType>
    static void bindProperty(const string& propName, PropType (*getter)(T*), void (*setter)(T*, const PropType&) = nullptr) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        methodQueue().push_back({className, "get_" + propName,
            [getter](vector<Value>& args) -> Value { return marshalToValue(getter(unwrapNative<T>(args[0]))); }});
        if (setter)
            methodQueue().push_back({className, "set_" + propName,
                [setter](vector<Value>& args) -> Value {
                    setter(unwrapNative<T>(args[0]), marshalFromValue<std::decay_t<PropType>>(args[1]));
                    return Value::null_v();
                }});
    }
    template <typename T, typename PropType>
    static void bindProperty(const string& propName, PropType (*getter)(T*), void (*setter)(T*, PropType)) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        methodQueue().push_back({className, "get_" + propName,
            [getter](vector<Value>& args) -> Value { return marshalToValue(getter(unwrapNative<T>(args[0]))); }});
        methodQueue().push_back({className, "set_" + propName,
            [setter](vector<Value>& args) -> Value {
                setter(unwrapNative<T>(args[0]), marshalFromValue<std::decay_t<PropType>>(args[1]));
                return Value::null_v();
            }});
    }
    template <typename T, typename Ret, typename... Args>
    static void bindMethod(const MethodDecl& decl, Ret (*fn)(T*, Args...)) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        methodQueue().push_back({className, decl.name,
            [fn](vector<Value>& args) -> Value {
                return invokeFree<T, Ret, Args...>(unwrapNative<T>(args[0]), fn, args, std::index_sequence_for<Args...>{});
            }});
    }
    template <typename T>
    static void bindDynamicType(std::function<const char*(const T*)> namer) {
        gs_regbindings_detail::dynamicNamers()[std::type_index(typeid(T))] =
            [namer](const void* p) -> const char* { return namer(static_cast<const T*>(p)); };
    }

    template <typename Derived, typename Base>
    static void bindBase() {
        using namespace gs_regbindings_detail;
        const string& derivedName = nativeTypeName<Derived>();
        const string& baseName = nativeTypeName<Base>();
        baseQueue().push_back({derivedName, baseName});
        static_assert(std::is_base_of_v<Base, Derived>,
            "Class::bindBase<Derived,Base>: Derived must actually inherit from Base in C++");
    }

    template <typename T>
    static void bindConstant(const string& constName, T value) {
        using namespace gs_regbindings_detail;
        const string& className = nativeTypeName<T>();
        constantQueue().push_back({className, constName, [value](GC& gc) {
            return wrapNative<T>(gc, gs_regbindings_detail::nativeTypeName<T>(), make_shared<T>(value));
        }});
    }

    template <typename E>
    static void bindEnum(const string& enumName, std::initializer_list<pair<string, E>> members) {
        gs_regbindings_detail::nativeTypeNames()[std::type_index(typeid(E))] = enumName;
        for (auto& m : members)
            enumQueue().push_back({enumName, m.first, (int64_t)m.second});
    }

    static void applyTo(RegInterp& vm) {
        using namespace gs_regbindings_detail;
        activeGC() = &vm.gc();
        activeInterp() = &vm;

        for (auto& c : classQueue())
            vm.registerNativeClass(mangleNamespaceClass("", c.name), c.isStruct);

        for (auto& c : ctorQueue())
            vm.registerNativeCtor(mangleNamespaceClass("", c.className), c.arity, c.handler);

        for (auto& f : fieldQueue())
            vm.registerNativeField(mangleNamespaceClass("", f.className), f.fieldName, f.getter, f.setter);

        for (auto& m : methodQueue())
            vm.registerNativeMethod(mangleNamespaceClass("", m.className), m.methodName, m.handler);

        for (auto& o : operatorQueue())
            vm.registerNativeOperator(mangleNamespaceClass("", o.className), o.opSuffix, o.handler);

        for (auto& e : enumQueue())
            vm.registerNativeMethod(mangleNamespaceClass("", e.enumName), e.memberName,
                [val = e.value](vector<Value>&) -> Value { return Value::fromInt(val); });

        for (auto& c : constantQueue())
            vm.registerNativeMethod(mangleNamespaceClass("", c.className), c.constName,
                [makeValue = c.makeValue, &vm](vector<Value>&) -> Value { return makeValue(vm.gc()); });

        for (auto& b : baseQueue())
            vm.registerNativeBase(mangleNamespaceClass("", b.derivedName), mangleNamespaceClass("", b.baseName));
    }

private:
    struct ClassEntry    { string name; bool isStruct; };
    struct CtorEntry     { string className; int arity; NativeHandler handler; };
    struct FieldEntry    { string className, fieldName; NativeHandler getter, setter; };
    struct MethodEntry   { string className, methodName; NativeHandler handler; };
    struct OperatorEntry { string className, opSuffix; NativeHandler handler; };
    struct EnumEntry     { string enumName, memberName; int64_t value; };
    struct ConstantEntry { string className, constName; std::function<Value(GC&)> makeValue; };
    struct BaseEntry     { string derivedName, baseName; };

    static vector<ClassEntry>&    classQueue()    { static vector<ClassEntry> v; return v; }
    static vector<CtorEntry>&     ctorQueue()     { static vector<CtorEntry> v; return v; }
    static vector<FieldEntry>&    fieldQueue()    { static vector<FieldEntry> v; return v; }
    static vector<MethodEntry>&   methodQueue()   { static vector<MethodEntry> v; return v; }
    static vector<OperatorEntry>& operatorQueue() { static vector<OperatorEntry> v; return v; }
    static vector<EnumEntry>&     enumQueue()     { static vector<EnumEntry> v; return v; }
    static vector<ConstantEntry>& constantQueue() { static vector<ConstantEntry> v; return v; }
    static vector<BaseEntry>&     baseQueue()     { static vector<BaseEntry> v; return v; }

    template <typename T, typename... Args, size_t... I>
    static shared_ptr<void> makeNative(vector<Value>& args, std::index_sequence<I...>) {
        return std::static_pointer_cast<void>(
            make_shared<T>(marshalFromValue<std::decay_t<Args>>(args[I + 1])...));
    }

    template <typename T, typename Ret, typename... Args, size_t... I>
    static Value invokeFree(T* self, Ret (*fn)(T*, Args...), vector<Value>& args, std::index_sequence<I...>) {
        if constexpr (std::is_void_v<Ret>) {
            fn(self, marshalFromValue<std::decay_t<Args>>(args[I + 1])...);
            return Value::null_v();
        } else {
            return marshalToValue(fn(self, marshalFromValue<std::decay_t<Args>>(args[I + 1])...));
        }
    }
    template <typename T, typename Ret, typename... Args, size_t... I>
    static Value invokeMethod(T* self, Ret (T::*fn)(Args...), vector<Value>& args, std::index_sequence<I...>) {
        if constexpr (std::is_void_v<Ret>) {
            (self->*fn)(marshalFromValue<std::decay_t<Args>>(args[I + 1])...);
            return Value::null_v();
        } else if constexpr (std::is_pointer_v<Ret>) {
            // T* / const T* — see the return-semantics table in
            // docs/native_bindings.md. A raw pointer return never
            // implies ownership transfer in idiomatic C++ (that's what
            // unique_ptr/shared_ptr are for), so this is always a
            // StorageType::Native reference into memory something else
            // owns, or null for nullptr — never a copy.
            using Pointee = std::remove_cv_t<std::remove_pointer_t<Ret>>;
            Ret result = (self->*fn)(marshalFromValue<std::decay_t<Args>>(args[I + 1])...);
            if (!result) return Value::null_v();
            if constexpr (std::is_same_v<Pointee, T>) { if (result == self) return args[0]; }
            return wrapNativeRefDyn<Pointee>(const_cast<Pointee*>(result));
        } else if constexpr (std::is_reference_v<Ret> && std::is_same_v<std::decay_t<Ret>, T>) {
            // The common fluent-builder idiom: `T& setX(...) { ...; return
            // *this; }`. marshalToValue's generic path would otherwise
            // COPY the referenced object into a brand-new, independently
            // owned Value -- silently breaking the chain (a later call
            // mutates the copy, not the original the script variable
            // still points at) and, for a polymorphic T, slicing a
            // derived object down to its T base. When the method really
            // did return *self (by far the common case), hand back the
            // SAME Value it was called through instead of copying.
            Ret result = (self->*fn)(marshalFromValue<std::decay_t<Args>>(args[I + 1])...);
            if (&result == self) return args[0];
            return marshalToValue(result);
        } else {
            return marshalToValue((self->*fn)(marshalFromValue<std::decay_t<Args>>(args[I + 1])...));
        }
    }
    template <typename T, typename Ret, typename... Args, size_t... I>
    static Value invokeConstMethod(const T* self, Ret (T::*fn)(Args...) const, vector<Value>& args, std::index_sequence<I...>) {
        if constexpr (std::is_void_v<Ret>) {
            (self->*fn)(marshalFromValue<std::decay_t<Args>>(args[I + 1])...);
            return Value::null_v();
        } else if constexpr (std::is_pointer_v<Ret>) {
            using Pointee = std::remove_cv_t<std::remove_pointer_t<Ret>>;
            Ret result = (self->*fn)(marshalFromValue<std::decay_t<Args>>(args[I + 1])...);
            if (!result) return Value::null_v();
            if constexpr (std::is_same_v<Pointee, T>) { if (result == self) return args[0]; }
            return wrapNativeRefDyn<Pointee>(const_cast<Pointee*>(result));
        } else if constexpr (std::is_reference_v<Ret> && std::is_same_v<std::decay_t<Ret>, T>) {
            Ret result = (self->*fn)(marshalFromValue<std::decay_t<Args>>(args[I + 1])...);
            if (&result == self) return args[0];
            return marshalToValue(result);
        } else {
            return marshalToValue((self->*fn)(marshalFromValue<std::decay_t<Args>>(args[I + 1])...));
        }
    }

    template <typename T, typename Ret, typename... Args>
    static NativeHandler makeMethodHandler(Ret (T::*fn)(Args...)) {
        return [fn](vector<Value>& args) -> Value {
            T* self = unwrapNative<T>(args[0]);
            return invokeMethod<T, Ret, Args...>(self, fn, args, std::index_sequence_for<Args...>{});
        };
    }
    template <typename T, typename Ret, typename... Args>
    static NativeHandler makeConstMethodHandler(Ret (T::*fn)(Args...) const) {
        return [fn](vector<Value>& args) -> Value {
            const T* self = unwrapNative<T>(args[0]);
            return invokeConstMethod<T, Ret, Args...>(self, fn, args, std::index_sequence_for<Args...>{});
        };
    }
};

// ─────────────────────────────────────────────────────────────────────
// [Export] fields — let the host supply (or decline to supply) the value
// of a script field.
//
//   // script side                           // host side
//   public class Test {                      Exports::bind<float>("Test", "baseY",
//       [Export]                                 []() -> std::optional<float> {
//       float baseY = 8.0f;                          return 12.5f;      // host value wins
//   }                                            });
//
// When a `Test` is constructed, the VM stores the script's own value (8.0f), then asks the
// host. A value from the host overwrites the field; std::nullopt ("I have nothing for
// this") leaves the script's value. Call Exports::applyTo(vm) before running script code
// (right next to Class::applyTo(vm)).
// ─────────────────────────────────────────────────────────────────────
class Exports {
public:
    using Request  = RegInterp::ExportRequest;
    using Provider = std::function<std::optional<Value>(const Request&)>;

    // The host's value for ONE field. The getter returns std::nullopt to decline.
    template <typename T>
    static void bind(const string& className, const string& fieldName,
                     std::function<std::optional<T>()> getter) {
        fieldQueue().push_back({className, fieldName,
            [getter](const Request&) -> std::optional<Value> {
                auto v = getter();
                if (!v) return std::nullopt;
                return marshalToValue(*v);
            }});
    }

    // A fixed host value for one field.
    template <typename T>
    static void bindValue(const string& className, const string& fieldName, T value) {
        fieldQueue().push_back({className, fieldName,
            [value](const Request&) -> std::optional<Value> { return marshalToValue(value); }});
    }

    // Same as bind(), but the getter sees the Request (class, field, declared type, the
    // object being constructed, the script's current value) — for per-instance values.
    static void bindDynamic(const string& className, const string& fieldName, Provider p) {
        fieldQueue().push_back({className, fieldName, std::move(p)});
    }

    // Catch-all: asked for every [Export] field that has no per-field binding above
    // (e.g. a scene/config loader that looks values up by class + field name).
    static void bindProvider(Provider p) { catchAll() = std::move(p); }

    static void applyTo(RegInterp& vm) {
        gs_regbindings_detail::activeGC() = &vm.gc();
        gs_regbindings_detail::activeInterp() = &vm;
        for (auto& f : fieldQueue()) {
            Provider p = f.provider;
            vm.registerExportField(f.className, f.fieldName,
                [p](const Request& r, Value& out) -> bool {
                    auto v = p(r);
                    if (!v) return false;
                    out = *v;
                    return true;
                });
        }
        if (catchAll()) {
            Provider p = catchAll();
            vm.registerExportProvider([p](const Request& r, Value& out) -> bool {
                auto v = p(r);
                if (!v) return false;
                out = *v;
                return true;
            });
        }
    }

private:
    struct FieldEntry { string className, fieldName; Provider provider; };
    static vector<FieldEntry>& fieldQueue() { static vector<FieldEntry> v; return v; }
    static Provider&           catchAll()   { static Provider p; return p; }
};
