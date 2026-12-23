
#pragma once
#include "gs_types.h"
#include <cstdint>
#include <variant>

enum class RVT : uint8_t {
    Null,
    Int,
    Long,
    Float,
    Double,
    Bool,
    Char,
    Byte,
    Short,
    UShort,
    UInt,
    ULong,
    Void,
    ObjectRef,
    ArrayRef,
    Struct,
    Reference,
    Callable,
    Pointer,
};

inline char rvtChar(RVT t) {
    switch (t) {
        case RVT::Int:     return 'I';
        case RVT::Long:    return 'L' ;
        case RVT::Float:   return 'F';
        case RVT::Double:  return 'D';
        case RVT::Bool:    return 'Z';
        case RVT::Char:    return 'C';
        case RVT::Byte:    return 'B';
        case RVT::Short:   return 'S';
        case RVT::UShort:  return 'U';
        case RVT::UInt:    return 'J';
        case RVT::ULong:   return 'K';
        case RVT::Void:    return 'V';
        // 'T' = primitive String (descriptor only; strings are VT::String values, never class refs)
        case RVT::Null:    return 'N';
        default:           return '?';
    }
}

inline string mangleNamespaceClass(const string& ns, const string& className) {
    string path = ns;
    for (auto& c : path) if (c == '.') c = '/';
    string out = "C";
    if (!path.empty()) { out += path; out += "/"; }
    out += className;
    out += ";";
    return out;
}

inline string mangleStructName(const string& structName) {
    return "K" + structName;
}

inline string mangleArrayName(const string& elementDescriptor) {
    return "[" + elementDescriptor;
}

inline string typeDescriptorFromParts(char primitiveChar, const string& classOrStructOrArrayMangled, bool isPrimitive) {
    if (isPrimitive) return string(1, primitiveChar);
    return classOrStructOrArrayMangled;
}

inline string mangleMethodRef(const string& classMangled, const string& methodName,
                               const vector<string>& argDescriptors, const string& retDescriptor) {
    string out = classMangled + "::" + methodName + "(";
    for (auto& a : argDescriptors) out += a;
    out += ")" + retDescriptor;
    return out;
}

inline string mangleFieldRef(const string& classMangled, const string& fieldName, const string& typeDescriptor) {
    return classMangled + "::" + fieldName + "(" + typeDescriptor + ")";
}

enum class CPTag : uint8_t {
    Utf8, String, Int32, Int64, Float32, Float64,
    MethodRef, FieldRef, PropertyRef, EventRef,
    ClassRef, TypeRef, Namespace, Signature, Blob,
};

struct CPEntry {
    CPTag tag{CPTag::Utf8};
    string   strVal;
    int32_t  i32Val{0};
    int64_t  i64Val{0};
    float    f32Val{0};
    double   f64Val{0};
    vector<uint8_t> blob;
};

class ConstantPool {
public:
    uint32_t internUtf8(const string& s)      { return intern(CPTag::Utf8, s); }
    uint32_t internString(const string& s)    { return intern(CPTag::String, s); }
    uint32_t internMethodRef(const string& s) { return intern(CPTag::MethodRef, s); }
    uint32_t internFieldRef(const string& s)  { return intern(CPTag::FieldRef, s); }
    uint32_t internClassRef(const string& s)  { return intern(CPTag::ClassRef, s); }
    uint32_t internTypeRef(const string& s)   { return intern(CPTag::TypeRef, s); }
    uint32_t internNamespace(const string& s) { return intern(CPTag::Namespace, s); }
    uint32_t internSignature(const string& s) { return intern(CPTag::Signature, s); }
    uint32_t internTagged(CPTag tag, const string& s) { return intern(tag, s); }

    uint32_t internInt32(int32_t v) {
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].tag == CPTag::Int32 && entries[i].i32Val == v) return (uint32_t)i;
        CPEntry e; e.tag = CPTag::Int32; e.i32Val = v; entries.push_back(e);
        return (uint32_t)entries.size() - 1;
    }
    uint32_t internInt64(int64_t v) {
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].tag == CPTag::Int64 && entries[i].i64Val == v) return (uint32_t)i;
        CPEntry e; e.tag = CPTag::Int64; e.i64Val = v; entries.push_back(e);
        return (uint32_t)entries.size() - 1;
    }
    uint32_t internFloat32(float v) {
        CPEntry e; e.tag = CPTag::Float32; e.f32Val = v; entries.push_back(e);
        return (uint32_t)entries.size() - 1;
    }
    uint32_t internFloat64(double v) {
        CPEntry e; e.tag = CPTag::Float64; e.f64Val = v; entries.push_back(e);
        return (uint32_t)entries.size() - 1;
    }

    const CPEntry& at(uint32_t idx) const { return entries.at(idx); }
    size_t size() const { return entries.size(); }
    const vector<CPEntry>& all() const { return entries; }

private:
    uint32_t intern(CPTag tag, const string& s) {
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].tag == tag && entries[i].strVal == s) return (uint32_t)i;
        CPEntry e; e.tag = tag; e.strVal = s; entries.push_back(e);
        return (uint32_t)entries.size() - 1;
    }
    vector<CPEntry> entries;
};

enum class ROp : uint16_t {
    Nop,
    DebugBreak,

    LdcInt, LdcIntS,
    LdcLong,
    LdcFloat,
    LdcDouble,
    LdcBool,
    LdcChar,
    LdcByte,
    LdcShort,
    LdStr,
    LdNull,

    Move,
    Mov,

    LdLoc, StLoc, LdLocA,

    NewObj,

    NewArr,
    LdElem, StElem,
    LdLen,
    LdElemA,

    InitObj,
    StObj,
    LdObj,

    Add, Sub, Mul, Div, Mod, Neg,

    CEq, CGt, CLt, CGe, CLe, CNe,

    And, Or, Xor, Not,

    Shl, Shr, UShr, Rol, Ror, BitNot, BitAnd, BitOr,

    Inc, Dec,

    Jmp, BrTrue, BrFalse, Switch,

    ClassCast, IsInst, Box, Unbox, Clone, Cast, Sizeof, Default, IsNull,

    TryBegin, TryEnd, Catch, MovException, Leave, Finally, Rethrow, Throw,

    CallDirect, CallVirtual, CallStatic, CallInterface, CallCallable,
    MovResult,

    Ret, RetVal,

    LdFld, LdFldA, LdSFld, StFld, StSFld,

    Clear, Pin, Unpin,

    MonitorEnter, MonitorExit,

    LdToken,

    LdFtn, NewDelegate,

    In,

    AddImm, SubImm, MulImm,

    // Resumable functions (async methods / iterators). Await: rd = result of awaiting task rs1 (suspends the frame while
    // the task is pending; the instruction is re-run on resume). Yield: hands rs1 to the iterator's consumer and suspends.
    Await, Yield,
    // lock(x): LockEnter blocks until this thread owns x's monitor, then acquires the latest shared state; LockExit publishes
    // what the thread wrote to x's object graph and releases the monitor. rs1 = x.
    LockEnter, LockExit,
};

struct ClassTableEntry;

struct RInstr {
    ROp      op{ROp::Nop};

    uint16_t rd{0}, rs1{0}, rs2{0};

    int64_t  immInt{0};
    double   immFloat{0};

    uint32_t cpIndex{0xFFFFFFFFu};

    int32_t  jumpTarget{-1};
    string   label;

    vector<pair<int32_t, string>> switchTable;

    vector<uint16_t> callArgs;

    string   catchType;

    mutable int32_t cachedFnIdx{-1};

    mutable const void* cachedNative{nullptr};

    mutable const void* cachedFieldIndexMap{nullptr};
    mutable int32_t cachedFieldSlot{-1};

    mutable bool cachedClassInitDone{false};
    mutable bool cachedNewObjResolved{false};
    mutable ClassTableEntry* cachedNewObjClass{nullptr};
    mutable bool cachedNewObjIsNative{false};
    mutable bool cachedNewObjIsString{false};
    mutable bool cachedNewObjIsDict{false};
    mutable const void* cachedNewObjFieldIndex{nullptr};

    mutable ClassTableEntry* cachedNewObjFieldOwnerClass{nullptr};

    mutable string  cachedVirtualType;
    mutable int32_t cachedVirtualFnIdx{-1};

    uint32_t line{0};
};

enum class MethodFlags : uint32_t {
    None      = 0,
    Public    = 1 << 0,
    Private   = 1 << 1,
    Static    = 1 << 2,
    Virtual   = 1 << 3,
    Native    = 1 << 4,
    Abstract  = 1 << 5,
    Final     = 1 << 6,
    Internal  = 1 << 7,
    Async     = 1 << 8,    // async method: returns a Task, body runs as a resumable frame
    Generator = 1 << 9,    // iterator method (contains yield): returns an IEnumerator
};
inline MethodFlags operator|(MethodFlags a, MethodFlags b) {
    return (MethodFlags)((uint32_t)a | (uint32_t)b);
}
inline bool hasFlag(MethodFlags flags, MethodFlags bit) {
    return ((uint32_t)flags & (uint32_t)bit) != 0;
}

struct MethodTableEntry {
    string       methodRef;
    string       name;
    string       signature;
    string       ownerClass;
    MethodFlags  flags{MethodFlags::None};
    uint16_t     maxRegisters{0};
    uint8_t      maxArguments{0};
    uint32_t     codeOffset{0};
    uint32_t     codeSize{0};
    uint16_t     localCount{0};
    uint32_t     exceptionTableOffset{0xFFFFFFFFu};
    uint32_t     debugTableOffset{0xFFFFFFFFu};
};

struct FieldTableEntry {
    string   fieldRef;
    string   name;
    string   typeDescriptor;
    uint32_t flags{0};
    uint32_t offset{0};
};

struct PropertyTableEntry {
    string name;
    string typeDescriptor;
    string getterMethodRef;
    string setterMethodRef;
    string backingFieldRef;
    bool isStatic{false};
};

struct EventTableEntry {
    string name;
    string delegateTypeDescriptor;
    string addMethodRef;
    string removeMethodRef;
};

struct InterfaceTableEntry {
    string interfaceClassRef;
    vector<pair<string, string>> methodSlots;
};

struct TypeTableEntry {
    string typeDescriptor;
    RVT    kind{RVT::Void};
    uint32_t size{0};
    uint32_t alignment{0};
};

struct ClassTableEntry {
    string   classRef;
    string   parent;
    vector<string> virtualMethods;
    vector<string> staticMethodRefs;
    vector<InterfaceTableEntry> interfaceSlots;
    vector<FieldTableEntry>     fields;
    vector<PropertyTableEntry>  properties;
    vector<EventTableEntry>     events;
    uint32_t size{0};
    uint32_t alignment{0};
    string   staticInitMethodRef;
    bool     isValueType{false};      // `struct`
};

struct DebugRegisterEntry {
    uint32_t slot{0};
    string   name;
    string   type;
    uint16_t reg{0};
    uint32_t startPC{0};
    uint32_t endPC{0};
};

struct ExceptionTableEntry {
    uint32_t startPC{0};
    uint32_t endPC{0};
    uint32_t handlerPC{0};
    string   catchType;
    bool     isFinally{false};
};

struct RFuncBC {
    string             name;
    vector<RInstr>     code;
    uint16_t           maxRegisters{0};
    uint8_t            maxArguments{0};
    vector<DebugRegisterEntry>   debugTable;
    vector<ExceptionTableEntry>  exceptionTable;
    MethodTableEntry   tableEntry;
};

struct RProgBC {
    vector<RFuncBC>            functions;
    ConstantPool               constPool;
    vector<ClassTableEntry>    classTable;
    vector<TypeTableEntry>     typeTable;
    string                     entryPointMethodRef;
    string                     srcHash;
    vector<string>             importedModules;
};

