
#pragma once

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

#include "runtime/u_allocator.h"

using namespace std;

enum class TypeKind : uint8_t {
    Unknown = 0,
    Void,
    Bool,
    Char,
    Int8, Int16, Int32, Int64,
    UInt8, UInt16, UInt32, UInt64,
    Float32, Float64,
    String,
    CString,
    Pointer,
    Reference,
    Array,
    Struct,
    Callable,
    Null,
};

struct TypeInfo {
    TypeKind             kind{TypeKind::Unknown};
    uint8_t              ptrDepth{0};
    shared_ptr<TypeInfo> inner;
    string               name;

    bool isInteger()   const { return kind >= TypeKind::Int8  && kind <= TypeKind::UInt64; }
    bool isFloat()     const { return kind == TypeKind::Float32 || kind == TypeKind::Float64; }
    bool isNumeric()   const { return isInteger() || isFloat() || kind == TypeKind::Char; }
    bool isPointer()   const { return kind == TypeKind::Pointer; }
    bool isRef()       const { return kind == TypeKind::Reference; }
    bool isPrimitive() const { return isNumeric() || kind == TypeKind::Bool || kind == TypeKind::Char; }
    bool isCString()   const { return kind == TypeKind::CString; }

    string mangle() const {
        switch (kind) {
            case TypeKind::Void:    return "v";
            case TypeKind::Bool:    return "b";
            case TypeKind::Char:    return "c";
            case TypeKind::Int8:    return "i8";
            case TypeKind::Int16:   return "i16";
            case TypeKind::Int32:   return "i32";
            case TypeKind::Int64:   return "i64";
            case TypeKind::UInt8:   return "u8";
            case TypeKind::UInt16:  return "u16";
            case TypeKind::UInt32:  return "u32";
            case TypeKind::UInt64:  return "u64";
            case TypeKind::Float32: return "f32";
            case TypeKind::Float64: return "f64";
            case TypeKind::String:  return "str";
            case TypeKind::CString: return "cstr";
            case TypeKind::Null:    return "null";
            case TypeKind::Pointer: return "p" + to_string(ptrDepth) + "_" + (inner ? inner->mangle() : "?");
            case TypeKind::Struct:  return "S_" + name;
            case TypeKind::Array:   return "arr_" + (inner ? inner->mangle() : "?");
            default:                return "?";
        }
    }

    string display() const {
        switch (kind) {
            case TypeKind::Void:    return "void";
            case TypeKind::Bool:    return "bool";
            case TypeKind::Char:    return "char";
            case TypeKind::Int8:    return "int8";
            case TypeKind::Int16:   return "int16";
            case TypeKind::Int32:   return "int";
            case TypeKind::Int64:   return "long";
            case TypeKind::UInt8:   return "uint8";
            case TypeKind::UInt16:  return "uint16";
            case TypeKind::UInt32:  return "uint32";
            case TypeKind::UInt64:  return "uint64";
            case TypeKind::Float32: return "float";
            case TypeKind::Float64: return "double";
            case TypeKind::String:  return "string";
            case TypeKind::CString: return "cstring";
            case TypeKind::Null:    return "null";
            case TypeKind::Pointer: return (inner ? inner->display() : "?") + string(ptrDepth, '*');
            case TypeKind::Struct:  return name;
            case TypeKind::Array:   return (name.empty() ? "?" : name) + "[]";
            default:                return "unknown";
        }
    }

    static TypeInfo parse(const string& s) {
        TypeInfo t;
        if (s == "void")               { t.kind = TypeKind::Void;    return t; }
        if (s == "bool")               { t.kind = TypeKind::Bool;    return t; }
        if (s == "boolean")            { t.kind = TypeKind::Bool;    return t; }
        if (s == "char")               { t.kind = TypeKind::Char;    return t; }
        if (s == "byte")               { t.kind = TypeKind::Int8;    return t; }
        if (s == "short")              { t.kind = TypeKind::Int16;   return t; }
        if (s == "int8")               { t.kind = TypeKind::Int8;    return t; }
        if (s == "int16")              { t.kind = TypeKind::Int16;   return t; }
        if (s == "int" || s == "int32"){ t.kind = TypeKind::Int32;   return t; }
        if (s == "long"|| s == "int64"){ t.kind = TypeKind::Int64;   return t; }
        if (s == "uint8")              { t.kind = TypeKind::UInt8;   return t; }
        if (s == "uint16")             { t.kind = TypeKind::UInt16;  return t; }
        if (s == "uint32")             { t.kind = TypeKind::UInt32;  return t; }
        if (s == "uint" || s == "uint64") { t.kind = TypeKind::UInt64;  return t; }
        if (s == "float" || s == "float32")  { t.kind = TypeKind::Float32; return t; }
        if (s == "double"|| s == "float64")  { t.kind = TypeKind::Float64; return t; }
        if (s == "string")             { t.kind = TypeKind::String;  return t; }
        if (s == "cstring")            { t.kind = TypeKind::CString; return t; }
        if (s == "null")               { t.kind = TypeKind::Null;    return t; }
        if (!s.empty() && s.back() == '*') {
            t.kind = TypeKind::Pointer;
            string base = s.substr(0, s.size() - 1);
            t.ptrDepth = 1;
            while (!base.empty() && base.back() == '*') { t.ptrDepth++; base.pop_back(); }
            t.inner = make_shared<TypeInfo>(TypeInfo::parse(base));
            return t;
        }
        if (s.size() >= 2 && s.compare(s.size()-2, 2, "[]") == 0) {
            t.kind = TypeKind::Array;
            string elem = s.substr(0, s.size() - 2);
            t.inner = make_shared<TypeInfo>(TypeInfo::parse(elem));
            t.name  = elem;
            return t;
        }
        if (s == "array") { t.kind = TypeKind::Array; return t; }
        t.kind = TypeKind::Struct;
        t.name = s;
        return t;
    }

    static TypeInfo unknown() { TypeInfo t; t.kind = TypeKind::Unknown; return t; }
    static TypeInfo null_t()  { TypeInfo t; t.kind = TypeKind::Null;    return t; }
    static TypeInfo ptr(TypeInfo inner_t, uint8_t depth = 1) {
        TypeInfo t;
        t.kind = TypeKind::Pointer;
        t.ptrDepth = depth;
        t.inner = make_shared<TypeInfo>(move(inner_t));
        return t;
    }

    bool compatibleWith(const TypeInfo& other) const {
        if (kind == TypeKind::Unknown || other.kind == TypeKind::Unknown) return true;
        if (kind == TypeKind::Null    || other.kind == TypeKind::Null)    return true;
        if (kind == other.kind) {
            if (kind == TypeKind::Struct)  return name == other.name;
            if (kind == TypeKind::Pointer) return inner && other.inner && inner->compatibleWith(*other.inner);
            if (kind == TypeKind::Array) {
                if (!inner || !other.inner) return true;
                return inner->compatibleWith(*other.inner);
            }
            return true;
        }
        if (isNumeric() && other.isNumeric()) return true;
        if ((kind == TypeKind::CString || kind == TypeKind::String) &&
            (other.kind == TypeKind::CString || other.kind == TypeKind::String)) return true;
        return false;
    }
};

enum class VT : uint8_t {
    Null,
    String, CString, Array, Struct, Callable, NativeObj,
    Pointer,
    Boolean,
    Byte,
    Char,
    Short,
    Int,
    Long,
    UInt,
    UInt64,
    Float,
    Double,
    Number,
    Bool,
};

struct GCObject {
    bool marked{false};
    virtual ~GCObject() = default;
    virtual void markRefs(class GC&) {}
    virtual size_t gcSize() const { return sizeof(GCObject); }
    virtual struct DictObj* asDictObjOrNull() { return nullptr; }
};
struct ArrayObj;
struct StructObj;
struct NativeObj;
struct DictObj;

struct ValueAux {
    string str;
    shared_ptr<TypeInfo> typeInfo;
};

struct Value {
    VT type{VT::Null};
    uint8_t _pad[7]{};

    union {
        uint8_t   bval;
        int8_t    i1;
        uint16_t  u2;
        int16_t   i2;
        int32_t   i4;
        uint32_t  u4;
        int64_t   i8;
        uint64_t  u8;
        float     f4;
        double    f8;
        GCObject* obj;
        int64_t   ival;
        uint64_t  uval;
        double    number;
    };

    ValueAux* aux = nullptr;

    const string& auxStr() const { static const string kEmpty; return aux ? aux->str : kEmpty; }
    shared_ptr<TypeInfo> auxTypeInfo() const { return aux ? aux->typeInfo : nullptr; }

    static Value null_v()  { Value v; return v; }
    static Value null()    { return null_v(); }

    static Value num(double x)    { Value v; v.type=VT::Number; v.f8=x; return v; }

    static Value fromBoolean(uint8_t x)  { Value v; v.type=VT::Boolean; v.bval=x?1:0; return v; }
    static Value fromBool(bool x)        { Value v; v.type=VT::Bool;    v.bval=x?1:0; return v; }
    static Value fromByte(int8_t x)      { Value v; v.type=VT::Byte;    v.i1=x;       return v; }
    static Value fromChar(uint16_t x)    { Value v; v.type=VT::Char;    v.u2=x;       return v; }
    static Value fromShort(int16_t x)    { Value v; v.type=VT::Short;   v.i2=x;       return v; }
    static Value fromInt(int32_t x)      { Value v; v.type=VT::Int;     v.i4=x;       return v; }
    static Value fromUInt(uint32_t x)    { Value v; v.type=VT::UInt;    v.u4=x;       return v; }
    static Value fromLong(int64_t x)     { Value v; v.type=VT::Long;    v.i8=x;       return v; }
    static Value fromUInt64(uint64_t x)  { Value v; v.type=VT::UInt64;  v.u8=x;       return v; }
    static Value fromFloat(float x)      { Value v; v.type=VT::Float;   v.f4=x;       return v; }
    static Value fromDouble(double x)    { Value v; v.type=VT::Double;  v.f8=x;       return v; }

    static Value fromInt(int64_t x)  {
        if (x >= INT32_MIN && x <= INT32_MAX) return fromInt((int32_t)x);
        return fromLong(x);
    }
    static Value fromUInt(uint64_t x) {
        if (x <= UINT32_MAX) return fromUInt((uint32_t)x);
        return fromUInt64(x);
    }

    static Value fromStr(string s) {
        Value v; v.type=VT::String; v.obj=nullptr;
        v.aux = new ValueAux(); v.aux->str = move(s);
        return v;
    }
    static Value fromCString(const char* cs) {
        Value v; v.type=VT::CString; v.obj=nullptr;
        if (cs) { v.aux = new ValueAux(); v.aux->str = cs; }
        return v;
    }
    static Value fromCStringOwned(string s) {
        Value v; v.type=VT::CString; v.obj=nullptr;
        v.aux = new ValueAux(); v.aux->str = move(s);
        return v;
    }
    static Value fromStrObj(GCObject* o) {
        Value v; v.type=VT::String; v.obj=o; return v;
    }

    static Value fromObj(GCObject* o, VT t) {
        Value v; v.type=t; v.obj=o; return v;
    }

    static Value makeCallable(string n) {
        Value v; v.type=VT::Callable; v.obj=nullptr;
        v.aux = new ValueAux(); v.aux->str = move(n);
        return v;
    }

    static Value fromPtr(uint64_t addr, TypeInfo ti) {
        Value v; v.type=VT::Pointer; v.u8=addr;
        v.aux = new ValueAux(); v.aux->typeInfo = make_shared<TypeInfo>(move(ti));
        return v;
    }
    static Value nullptr_val(TypeInfo ti) { return fromPtr(0, move(ti)); }

    bool   asBoolean() const { return bval != 0; }
    int8_t  asByte()  const { return i1; }
    uint16_t asChar() const { return u2; }
    int16_t asShort() const { return i2; }
    int32_t asInt()   const { return i4; }
    uint32_t asUInt() const { return u4; }
    int64_t asLong()  const { return i8; }
    uint64_t asUInt64()const{ return u8; }
    float  asFloat()  const { return f4; }
    double asDouble() const { return f8; }
    GCObject* asObj() const { return obj; }
    void*  rawPtr()   const { return reinterpret_cast<void*>(u8); }

    bool isNull() const {
        return type==VT::Null
            || (type==VT::Pointer && u8==0)
            || ((type==VT::Struct||type==VT::Array||type==VT::NativeObj)&&obj==nullptr);
    }
    bool isTruthy() const {
        switch (type) {
            case VT::Null:    return false;
            case VT::Boolean: case VT::Bool: return bval != 0;
            case VT::Byte:    return i1 != 0;
            case VT::Short:   return i2 != 0;
            case VT::Int:     return i4 != 0;
            case VT::UInt:    return u4 != 0;
            case VT::Long:    return i8 != 0;
            case VT::UInt64:  return u8 != 0;
            case VT::Float:   return f4 != 0.0f;
            case VT::Double:  case VT::Number: return f8 != 0.0;
            case VT::Char:    return u2 != 0;
            case VT::Pointer: return u8 != 0;
            case VT::String:  return !auxStr().empty() || obj != nullptr;
            case VT::CString: return !auxStr().empty();
            case VT::Array: case VT::Struct: case VT::NativeObj: return obj != nullptr;
            case VT::Callable: return !auxStr().empty();
        }
        return false;
    }

    string typeName() const {
        switch (type) {
            case VT::Null:    return "null";
            case VT::Boolean: return "boolean";
            case VT::Bool:    return "bool";
            case VT::Byte:    return "byte";
            case VT::Char:    return "char";
            case VT::Short:   return "short";
            case VT::Int:     return "int";
            case VT::UInt:    return "uint";
            case VT::Long:    return "long";
            case VT::UInt64:  return "uint64";
            case VT::Float:   return "float";
            case VT::Double:  return "double";
            case VT::Number:  return "double";
            case VT::Pointer: return auxTypeInfo() ? auxTypeInfo()->display() : "ptr";
            case VT::String:  return "string";
            case VT::CString: return "cstring";
            case VT::Array:   return "array";
            case VT::Struct:  return "struct";
            case VT::NativeObj:return "native";
            case VT::Callable:return "callable";
        }
        return "?";
    }

    string toString() const {
        switch (type) {
            case VT::Null:    return "null";
            case VT::Boolean: case VT::Bool: return bval ? "true" : "false";
            case VT::Byte:    return to_string((int)i1);
            case VT::Short:   return to_string((int)i2);
            case VT::Int:     return to_string(i4);
            case VT::UInt:    return to_string(u4);
            case VT::Long:    return to_string(i8);
            case VT::UInt64:  return to_string(u8);
            case VT::Float:   { ostringstream o; o << f4; return o.str(); }
            case VT::Double:  {
                if (f8==(long long)f8 && !isinf(f8)){ ostringstream o; o<<(long long)f8; return o.str(); }
                ostringstream o; o << f8; return o.str();
            }
            case VT::Number:  {
                if (f8==(long long)f8 && !isinf(f8)){ ostringstream o; o<<(long long)f8; return o.str(); }
                ostringstream o; o << f8; return o.str();
            }
            case VT::Char:    return string(1, (char)(uint8_t)u2);
            case VT::Pointer: {
                if (u8==0) return "nullptr";
                ostringstream o; o << "0x" << hex << u8; return o.str();
            }
            case VT::String:  return auxStr().empty() && obj ? "<strobj>" : auxStr();
            case VT::CString: return auxStr();
            case VT::Array:   return "<array>";
            case VT::Struct:  return "<struct>";
            case VT::NativeObj: return "<native>";
            case VT::Callable:return "<callable:" + auxStr() + ">";
        }
        return "null";
    }

    double toNumber() const {
        switch (type) {
            case VT::Boolean: case VT::Bool: return bval ? 1.0 : 0.0;
            case VT::Byte:    return (double)i1;
            case VT::Short:   return (double)i2;
            case VT::Int:     return (double)i4;
            case VT::UInt:    return (double)u4;
            case VT::Long:    return (double)i8;
            case VT::UInt64:  return (double)u8;
            case VT::Float:   return (double)f4;
            case VT::Double: case VT::Number: return f8;
            case VT::Char:    return (double)u2;
            case VT::Pointer: return (double)u8;
            case VT::String: case VT::CString:
                try { return stod(auxStr()); } catch (...) { return 0.0; }
            default: return 0.0;
        }
    }
    int64_t  toInt()  const { return (int64_t)toNumber(); }
    uint64_t toUInt() const { return (uint64_t)toNumber(); }

    bool isNullPtr() const { return type==VT::Pointer && u8==0; }

    bool isAssignableTo(const TypeInfo& target) const {
        if (target.kind == TypeKind::Unknown) return true;
        if (target.kind == TypeKind::Null)    return isNull();
        switch (type) {
            case VT::Null:    return target.kind==TypeKind::Pointer||target.kind==TypeKind::Null;
            case VT::Double: case VT::Number: case VT::Float:
            case VT::Long:   case VT::Int:    case VT::Short: case VT::Byte:
            case VT::UInt:   case VT::UInt64: case VT::Char:
                              return target.isNumeric();
            case VT::Boolean: case VT::Bool:
                              return target.kind==TypeKind::Bool||target.isNumeric();
            case VT::String:  return target.kind==TypeKind::String||target.kind==TypeKind::CString;
            case VT::CString: return target.kind==TypeKind::CString||target.kind==TypeKind::String;
            case VT::Pointer: return target.kind==TypeKind::Pointer;
            case VT::Array:   return target.kind==TypeKind::Array;
            case VT::Struct:  return target.kind==TypeKind::Struct;
            default:          return true;
        }
    }
};

#include "gs_gsarray.h"

struct ArrayObj : GCObject {
    GSArray items;
    void markRefs(GC& gc) override;
    size_t gcSize() const override {
        return sizeof(ArrayObj) + items.capacity() * sizeof(Value);
    }
    Value& at(int64_t i) {
        if (i < 0 || (uint64_t)i >= items.size())
            throw runtime_error("Array index out of bounds: " + to_string(i));
        return items[(size_t)i];
    }
};

// A Struct's native payload is owned one of two ways:
//   VM     — nativePayload (shared_ptr<void>) is a real owner. The GC
//            frees the underlying C++ object when this wrapper becomes
//            unreachable (normal case: Class::bindConstructor, or any
//            by-value marshal of a bound C++ type back into script).
//   Native — nativeRef is a raw, non-owning pointer into memory the
//            HOST application owns (e.g. a game engine's own entity/
//            component store). The GC only ever collects the StructObj
//            *wrapper*; it never touches, frees, or otherwise manages
//            the pointee. Used by Class::wrapNativeRef — see
//            gs_regbindings.h.
enum class StorageType : uint8_t { VM, Native };

struct StructObj : GCObject {
    string typeName;
    unordered_map<string, Value> fields;
    vector<Value> slots;
    const unordered_map<string, int>* fieldIndex = nullptr;
    shared_ptr<void> nativePayload;   // StorageType::VM   — owning
    void*            nativeRef = nullptr; // StorageType::Native — non-owning
    StorageType      storage = StorageType::VM;
    bool             isValueType{false};   // an instance of a G# `struct`: copied on assignment / pass / return
    // True if this struct has ANY bound native payload to dispatch
    // native methods/fields/operators against, regardless of which
    // storage mode owns it. Every call site that used to check
    // `nativePayload` directly for that purpose should use this
    // instead, so StorageType::Native structs are dispatched to
    // exactly the same as StorageType::VM ones.
    bool hasNativePayload() const { return (bool)nativePayload || nativeRef != nullptr; }
    void markRefs(GC& gc) override;
    size_t gcSize() const override {
        return sizeof(StructObj)
             + fields.size() * (sizeof(Value) + 48)
             + slots.capacity() * sizeof(Value);
    }
};

#include "gs_gsdict.h"

struct DictObj : StructObj {
    GSDict table;
    ~DictObj() override { gsdictFree(table); }
    DictObj* asDictObjOrNull() override { return this; }
    void markRefs(GC& gc) override;
    size_t gcSize() const override {
        return sizeof(DictObj) + (size_t)table.capacity * sizeof(DictEntry);
    }
};

struct NativeObj : GCObject {
    shared_ptr<void> payload;
    string className;
    NativeObj(shared_ptr<void> p, string c) : payload(move(p)), className(move(c)) {}
    void markRefs(GC&) override {}
};

class PointerSet {
    static GCObject* tombstone() {
        static char dummy;
        return reinterpret_cast<GCObject*>(&dummy);
    }
    vector<GCObject*> slots_;
    size_t liveCount_ = 0;
    size_t usedCount_ = 0;

    static size_t hashPtr(const GCObject* p) {
        return std::hash<const void*>()(p);
    }
    void insertInternal(GCObject* p) {
        size_t cap = slots_.size();
        size_t i = hashPtr(p) % cap;
        while (slots_[i] != nullptr && slots_[i] != tombstone()) i = (i + 1) % cap;
        bool wasTombstone = (slots_[i] == tombstone());
        slots_[i] = p;
        liveCount_++;
        if (!wasTombstone) usedCount_++;
    }
    void rehash(size_t newCap) {
        vector<GCObject*> old = move(slots_);
        slots_.assign(newCap, nullptr);
        liveCount_ = 0;
        usedCount_ = 0;
        for (auto* p : old) if (p != nullptr && p != tombstone()) insertInternal(p);
    }
public:
    PointerSet() { slots_.assign(16, nullptr); }
    void insert(GCObject* p) {
        if (!p) return;
        if (count(p) > 0) return;
        if ((usedCount_ + 1) * 4 >= slots_.size() * 3) rehash(slots_.size() * 2);
        insertInternal(p);
    }
    void erase(GCObject* p) {
        if (!p) return;
        size_t cap = slots_.size();
        size_t i = hashPtr(p) % cap;
        for (size_t steps = 0; steps < cap; ++steps, i = (i + 1) % cap) {
            if (slots_[i] == nullptr) return;
            if (slots_[i] == p) { slots_[i] = tombstone(); liveCount_--; return; }
        }
    }
    size_t count(const GCObject* p) const {
        if (!p) return 0;
        size_t cap = slots_.size();
        size_t i = hashPtr(p) % cap;
        for (size_t steps = 0; steps < cap; ++steps, i = (i + 1) % cap) {
            if (slots_[i] == nullptr) return 0;
            if (slots_[i] == p) return 1;
        }
        return 0;
    }
    size_t size() const { return liveCount_; }
};

class GC {
    vector<GCObject*> heap_;
    PointerSet        live_;
    function<void()>         rootMarker_;

    vector<GCObject*>        externalRoots_;

    size_t bytesAllocated_{0};
    size_t liveBytes_{0};
    size_t threshold_;
    size_t minThreshold_;
    double growthFactor_;
    size_t collections_{0};
    size_t totalFreed_{0};
    size_t peakLive_{0};
    bool   collecting_{false};
    bool   autoEnabled_{true};

    struct CollectGuard {
        bool& flag;
        explicit CollectGuard(bool& f) : flag(f) { flag = true; }
        ~CollectGuard() { flag = false; }
    };

public:
    static constexpr size_t kDefaultMinThreshold = 256 * 1024;
    static constexpr double kDefaultGrowthFactor = 1.6;

    static constexpr double kLowYieldFraction = 0.10;
    static constexpr double kLowYieldBackoffMultiplier = 4.0;

    explicit GC(size_t minThreshold = kDefaultMinThreshold,
                double growthFactor = kDefaultGrowthFactor)
        : threshold_(minThreshold), minThreshold_(minThreshold), growthFactor_(growthFactor) {}

    ~GC() { for (auto* o : heap_) delete o; }

    void setRootMarker(function<void()> fn) { rootMarker_ = move(fn); }
    void setAutoCollect(bool on)            { autoEnabled_ = on; }
    void configure(size_t minThreshold, double growthFactor) {
        minThreshold_ = minThreshold;
        growthFactor_ = growthFactor;
        if (threshold_ < minThreshold_) threshold_ = minThreshold_;
    }

    static constexpr size_t kDefaultMaxBytes = 256ull * 1024 * 1024;
    size_t maxBytes_ = kDefaultMaxBytes;
    void setMaxBytes(size_t b) { maxBytes_ = b; }
    string oomMessage() const {
        return "OutOfMemoryError: heap allocation would exceed the configured limit of "
             + to_string(maxBytes_ / (1024 * 1024))
             + " MB — likely an unbounded allocation loop (e.g. objects endlessly appended "
               "to a list/array with nothing ever released), or a genuine need for more "
               "memory than this safety cap currently allows";
    }

    void addExternalRoot(GCObject* obj) {
        if (obj) externalRoots_.push_back(obj);
    }
    void removeExternalRoot(GCObject* obj) {
        auto it = find(externalRoots_.begin(), externalRoots_.end(), obj);
        if (it != externalRoots_.end()) externalRoots_.erase(it);
    }

    template<class T, class... A>
    T* make(A&&... a) {
        maybeCollect();
        auto* o = new T(forward<A>(a)...);
        size_t sz = o->gcSize();
        if (bytesAllocated_ + sz > maxBytes_) {
            delete o;
            throw runtime_error(oomMessage());
        }
        heap_.push_back(o);
        live_.insert(o);
        bytesAllocated_ += sz;
        return o;
    }

    void checkAndTrackGrowth(size_t additionalBytes) {
        if (bytesAllocated_ + additionalBytes > maxBytes_)
            throw runtime_error(oomMessage());
        bytesAllocated_ += additionalBytes;
    }

    void maybeCollect() {
        if (autoEnabled_ && !collecting_ && bytesAllocated_ >= threshold_) collect();
    }

    void collect() {
        if (collecting_) return;
        CollectGuard guard(collecting_);
        size_t before = heap_.size();
        if (rootMarker_) rootMarker_();
        for (auto* o : externalRoots_) markObject(o);
        sweep();
        size_t freed = before - heap_.size();
        totalFreed_ += freed;
        ++collections_;
        peakLive_ = max(peakLive_, liveBytes_);
        double reclaimedFraction = (before > 0) ? (double)freed / (double)before : 1.0;
        double effectiveGrowth = (reclaimedFraction < kLowYieldFraction)
            ? growthFactor_ * kLowYieldBackoffMultiplier
            : growthFactor_;
        threshold_ = max(minThreshold_, (size_t)(liveBytes_ * effectiveGrowth));
        bytesAllocated_ = 0;
    }

    bool isValid(const GCObject* o) const {
        return o && live_.count(const_cast<GCObject*>(o)) > 0;
    }
    GCObject* validate(GCObject* o, const string& ctx) const {
        if (!o)          throw runtime_error(ctx + ": null pointer");
        if (!isValid(o)) throw runtime_error(ctx + ": dangling/freed pointer");
        return o;
    }
    void markObject(GCObject* o) {
        if (!o || o->marked || !isValid(o)) return;
        o->marked = true;
        o->markRefs(*this);
    }
    static bool holdsGCObj(const Value& v) {
        switch (v.type) {
            case VT::Struct: case VT::Array: case VT::NativeObj: case VT::String:
                return true;
            default:
                return false;
        }
    }
    void markValue(const Value& v) {
        if (!holdsGCObj(v)) return;
        if (!v.obj || v.obj->marked) return;
        if (!isValid(v.obj)) {
#ifndef NDEBUG
            fprintf(stderr, "[GC] Warning: dangling pointer skipped during mark\n");
#endif
            return;
        }
        v.obj->marked = true;
        v.obj->markRefs(*this);
    }
    // Objects registered with watch() are reported to the free hook just before they are deleted (used to drop the
    // bookkeeping of shared-object replicas; see gs_vm_threads.inc).
    void setFreeHook(function<void(GCObject*)> h) { freeHook_ = move(h); }
    void watch(GCObject* o) { watched_.insert(o); }
    unordered_set<GCObject*>        watched_;
    function<void(GCObject*)>       freeHook_;

    void sweep() {
        vector<GCObject*> alive;
        alive.reserve(heap_.size());
        liveBytes_ = 0;
        for (auto* o : heap_) {
            if (!o->marked) { if (!watched_.empty() && watched_.erase(o) && freeHook_) freeHook_(o); live_.erase(o); delete o; }
            else            { o->marked = false; alive.push_back(o); liveBytes_ += o->gcSize(); }
        }
        heap_.swap(alive);
    }

    size_t bytesAllocated()  const { return bytesAllocated_; }    size_t threshold()       const { return threshold_; }
    size_t liveBytes()       const { return liveBytes_; }
    size_t heapObjectCount() const { return heap_.size(); }
    size_t collections()     const { return collections_; }
    size_t totalFreed()      const { return totalFreed_; }
    size_t peakLive()        const { return peakLive_; }
};

inline void ArrayObj::markRefs(GC& gc)  { for (auto& v : items)         gc.markValue(v); }
inline void StructObj::markRefs(GC& gc) {
    for (auto& [k, v] : fields) gc.markValue(v);
    for (auto& v : slots)       gc.markValue(v);
}
inline void DictObj::markRefs(GC& gc) {
    StructObj::markRefs(gc);
    for (uint32_t i = 0; i < table.capacity; ++i) {
        DictEntry& e = table.entries[i];
        if (e.state != GSDICT_OCCUPIED) continue;
        gc.markValue(e.key);
        gc.markValue(e.value);
    }
}

struct FieldDesc {
    string name;
    size_t offset;
    size_t size{8};
    bool   isDouble{true};
    int    jitIdx{-1};
};

struct StructDescriptor {
    string name;
    size_t cppSize{0};
    vector<FieldDesc>               fields;
    unordered_map<string, int>      fieldIdx;
    function<shared_ptr<void>()>    ctor;

    struct MethodDesc {
        function<Value(void*, vector<Value>)> handler;
        int arity{-1};
    };
    unordered_map<string, MethodDesc> methods;

    Value getField(void* raw, const string& fname) const {
        auto it = fieldIdx.find(fname);
        if (it == fieldIdx.end())
            throw runtime_error("Struct '" + name + "' has no field '" + fname + "'");
        const FieldDesc& fd = fields[it->second];
        uint8_t* ptr = (uint8_t*)raw + fd.offset;
        if (fd.isDouble) { double v; memcpy(&v, ptr, 8); return Value::num(v); }
        int64_t v; memcpy(&v, ptr, 8); return Value::num((double)v);
    }

    void setField(void* raw, const string& fname, const Value& val) const {
        auto it = fieldIdx.find(fname);
        if (it == fieldIdx.end())
            throw runtime_error("Struct '" + name + "' has no field '" + fname + "'");
        const FieldDesc& fd = fields[it->second];
        uint8_t* ptr = (uint8_t*)raw + fd.offset;
        if (fd.isDouble) { double v = val.toNumber(); memcpy(ptr, &v, 8); }
        else             { int64_t v = (int64_t)val.toNumber(); memcpy(ptr, &v, 8); }
    }

    Value callMethod(const string& mname, void* raw, vector<Value> args) const {
        auto it = methods.find(mname);
        if (it == methods.end())
            throw runtime_error("Struct '" + name + "' has no method '" + mname + "'");
        auto& md = it->second;
        if (md.arity >= 0 && (int)args.size() != md.arity)
            throw runtime_error("Struct '" + name + "::" + mname + "': expected " + to_string(md.arity) + " args");
        return md.handler(raw, move(args));
    }
};

inline int64_t gsTruncateInt(int64_t v, TypeKind k) {
    switch (k) {
        case TypeKind::Int8:   return (int64_t)(int8_t)v;
        case TypeKind::Int16:  return (int64_t)(int16_t)v;
        case TypeKind::Int32:  return (int64_t)(int32_t)v;
        case TypeKind::UInt8:  return (int64_t)(uint8_t)v;
        case TypeKind::UInt16: return (int64_t)(uint16_t)v;
        case TypeKind::UInt32: return (int64_t)(uint32_t)v;
        default:               return v;
    }
}

enum class TT {
    End, Ident, Number, String, RawString,

    Plus, Minus, Star, Slash, Percent,
    Ampersand,
    PlusPlus, MinusMinus,
    PlusEq, MinusEq, StarEq, SlashEq, PercentEq,
    Eq, EqEq, BangEq, Lt, Le, Gt, Ge,
    Bang, AndAnd, OrOr,
    Tilde, Caret, Pipe, ShiftR, ShiftL, UShiftR,
    Question,
    QDot,

    Dot, Comma, Semi, Colon, ColonColon,
    LParen, RParen, LBrace, RBrace, LBracket, RBracket,
    Arrow, AtSign,
    FatArrow,

    KwVoid, KwBool, KwChar,
    KwInt, KwInt8, KwInt16, KwInt32,
    KwUInt, KwUInt8, KwUInt16, KwUInt32, KwUInt64,
    KwFloat, KwFloat32, KwDouble, KwLong,
    KwString, KwCString,

    KwVar, KwLet, KwConst,
    KwFn, KwFunction, KwMain,
    KwReturn, KwClass, KwStruct, KwNew, KwDelegate,
    KwExtension,
    KwPublic, KwPrivate, KwProtected,
    KwStatic, KwOverride,
    KwAbstract, KwVirtual, KwSealed, KwFinal, KwReadonly,
    KwInterface, KwNative, KwBase, KwDefault,
    KwInstanceof, KwAs, KwThrows,
    KwGet, KwSet,
    KwValue,
    KwThis,

    KwUnsafe, KwAsm, KwVolatile, KwString_,
    KwAsmFn,

    KwIf, KwElse, KwWhile, KwFor, KwIn, KwStep,
    KwBreak, KwContinue,
    KwTry, KwCatch, KwThrow,
    KwFinally,

    KwImport, KwNull, KwNullptr, KwTrue, KwFalse,
    KwSizeof, KwCast,

    KwPackage,
    KwLegacyNamespace,   // 'namespace' — renamed to 'package'
    KwLegacyUsing,       // 'using'     — renamed to 'import'
    KwEnum,
    KwByte,
    KwShort,
    KwBoolean,

    KwCompile, KwNomangle,

    DotDot, DotDotEq,

    InterpString,

    Intrinsic,
};

struct Token {
    TT     type{TT::End};
    string lexeme;
    double number{0};
    bool   isFloatLiteral{false};
    int    line{1};
    int    col{1};
};

// Lexer/parser error carrying a precise source location, so the compiler can print
// it with the same rich format (file, line, col, caret snippet, hint) as semantic errors.
class SyntaxError : public runtime_error {
public:
    string code, msg, expected, found, hint;
    int line{1}, col{1}, span{1};
    SyntaxError(string code_, string msg_, int line_, int col_, int span_,
                string hint_ = "", string expected_ = "", string found_ = "")
        : runtime_error(msg_ + " at line " + to_string(line_)),
          code(move(code_)), msg(move(msg_)), expected(move(expected_)), found(move(found_)),
          hint(move(hint_)), line(line_), col(col_), span(span_ < 1 ? 1 : span_) {}
};

