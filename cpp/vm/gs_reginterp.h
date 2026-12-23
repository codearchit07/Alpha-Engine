
#pragma once
#include "gs_vfs.h"
#include "gs_regir.h"
#include "gs_jit_arm64.h"
#include "gs_regbytecode.h"
#include "gs_types.h"
#include "gs_lexer.h"
#include "gs_parser.h"
#include "gs_sema.h"
#include "gs_regirgen.h"
#include <iostream>
#include <sstream>
#include <functional>
#include <cctype>
#include <dlfcn.h>
#include <cstdlib>
#include <unordered_set>
#include <fstream>
#include <chrono>
#include <deque>
#include <algorithm>
#include "gs_task_rt.h"

using NativeHandler = std::function<Value(vector<Value>&)>;

struct GSException : std::exception {
    Value value;
    string msg;
    vector<string> trace;
    explicit GSException(Value v, string m, vector<string> t = {})
        : value(move(v)), msg(move(m)), trace(move(t)) {}
    const char* what() const noexcept override { return msg.c_str(); }
};

struct RegView {
    Value* data_;
    size_t size_;
    Value& operator[](size_t i) const { return data_[i]; }
    size_t size() const { return size_; }
    Value* data() const { return data_; }
};

class RegInterp {
    struct CoroObj;     // async/iterator frame (see gs_vm_threads.inc)
public:

    explicit RegInterp(RProgBC prog, string moduleDir = "./module", string projectRoot = ".")
        : prog_(move(prog)), moduleSearchDir_(move(moduleDir)), projectRoot_(move(projectRoot)) {
        regStack_.resize(kRegStackCapacity);
        regFrames_.reserve((size_t)maxCallDepth_ + 8);
        callStack_.reserve((size_t)maxCallDepth_ + 8);
        gc_.setRootMarker([this]() {
            for (RegView frame : regFrames_)
                for (size_t i = 0; i < frame.size(); ++i)
                    gc_.markValue(frame[i]);
            for (auto& [k, v] : staticFields_)
                gc_.markValue(v);
            gc_.markValue(lastResult_);
            gc_.markValue(pendingException_);
            markThreadRoots();
        });
        gc_.setAutoCollect(false);
        resolveImports();
        for (size_t i = 0; i < prog_.functions.size(); ++i)
            fnIndex_[prog_.functions[i].name] = i;
        for (auto& ct : prog_.classTable) classByRef_[ct.classRef] = &ct;
        for (auto& name : {"ArithmeticException", "NullReferenceException",
                            "IndexOutOfBoundsException", "NumberFormatException"})
            registerNativeBase(mangleNamespaceClass("", name), mangleNamespaceClass("", "Exception"));
        registerNativeBase(mangleNamespaceClass("", "DivisionByZeroException"),
                            mangleNamespaceClass("", "ArithmeticException"));
        registerNativeMethod(mangleNamespaceClass("", "System"), "HashOf", [](vector<Value>& args) -> Value {
            return Value::fromInt(args.empty() ? 0 : valueHash(args[0]));
        });
        registerNativeDictionaryMethods();
        registerThreadingNatives();
        gc_.setAutoCollect(true);
    }

    string moduleSearchDir_;
    string projectRoot_;

    void resolveImports() {
        unordered_set<string> loaded;
        vector<string> pending = prog_.importedModules;
        for (size_t idx = 0; idx < pending.size(); ++idx) {
            const string& ns = pending[idx];
            if (loaded.count(ns)) continue;
            loaded.insert(ns);
            string relPath = ns;
            for (auto& c : relPath) if (c == '.') c = '/';
            string sysPath = moduleSearchDir_ + "/" + relPath + ".gsrc";
            string projRcPath = projectRoot_ + "/" + relPath + ".gsrc";
            string projSrcPath = projectRoot_ + "/" + relPath + ".gs";
            RProgBC mod;
            const bool sysFound = gsvfs::exists(sysPath), projRcFound = gsvfs::exists(projRcPath);
            string projSrcText; const bool projSrcFound = gsvfs::readFile(projSrcPath, projSrcText);
            if (sysFound) {
                try { mod = RegBytecode::load(sysPath); }
                catch (const exception& ex) {
                    throw runtime_error("RegInterp: failed to load module '" + ns + "' from '"
                                         + sysPath + "': " + ex.what());
                }
            } else if (projRcFound) {
                try { mod = RegBytecode::load(projRcPath); }
                catch (const exception& ex) {
                    throw runtime_error("RegInterp: failed to load module '" + ns + "' from '"
                                         + projRcPath + "': " + ex.what());
                }
            } else if (projSrcFound) {
                std::stringstream ss; ss << projSrcText;
                try {
                    Lexer lex(ss.str());
                    auto tokens = lex.tokenize();
                    Parser parser(tokens);
                    auto stmts = parser.parseProgram();
                    SemanticAnalyser sema;
                    sema.setModuleSearchDir(moduleSearchDir_);
                    sema.setProjectRoot(projectRoot_);
                    sema.run(stmts);
                    RegIRGen gen;
                    gen.setModuleSearchDir(moduleSearchDir_);
                    gen.setProjectRoot(projectRoot_);
                    mod = gen.compile(stmts);
                } catch (const SemanticError& e) {
                    vector<string> srcLines; { std::stringstream ls(ss.str()); string l; while (std::getline(ls, l)) srcLines.push_back(l); }
                    string detail;
                    for (auto& d : e.diags) detail += d.toRichString(projSrcPath, srcLines) + "\n";
                    throw runtime_error("RegInterp: semantic analysis failed while compiling module '"
                                         + ns + "' from '" + projSrcPath + "' (" + to_string(e.diags.size())
                                         + " error(s))\n" + detail);
                } catch (const exception& ex) {
                    throw runtime_error("RegInterp: failed to compile module '" + ns + "' from '"
                                         + projSrcPath + "': " + ex.what());
                }
            } else {
                throw runtime_error("RegInterp: module '" + ns + "' not found — expected one of '"
                                     + sysPath + "', '" + projRcPath + "', or '" + projSrcPath + "'");
            }
            {
                string matchedPath = sysFound ? sysPath : (projRcFound ? projRcPath : projSrcPath);
                auto slash = matchedPath.find_last_of('/');
                string moduleDir = (slash == string::npos) ? string(".") : matchedPath.substr(0, slash);
                for (auto& ct : mod.classTable) classModuleDir_[ct.classRef] = moduleDir;
            }
            vector<uint32_t> remap(mod.constPool.size());
            for (size_t i = 0; i < mod.constPool.size(); ++i) {
                const CPEntry& e = mod.constPool.at((uint32_t)i);
                switch (e.tag) {
                    case CPTag::Utf8:       remap[i] = prog_.constPool.internUtf8(e.strVal); break;
                    case CPTag::String:     remap[i] = prog_.constPool.internString(e.strVal); break;
                    case CPTag::MethodRef:  remap[i] = prog_.constPool.internMethodRef(e.strVal); break;
                    case CPTag::FieldRef:   remap[i] = prog_.constPool.internFieldRef(e.strVal); break;
                    case CPTag::ClassRef:   remap[i] = prog_.constPool.internClassRef(e.strVal); break;
                    case CPTag::TypeRef:    remap[i] = prog_.constPool.internTypeRef(e.strVal); break;
                    case CPTag::Namespace:  remap[i] = prog_.constPool.internNamespace(e.strVal); break;
                    case CPTag::Signature:  remap[i] = prog_.constPool.internSignature(e.strVal); break;
                    case CPTag::Int32:      remap[i] = prog_.constPool.internInt32(e.i32Val); break;
                    case CPTag::Int64:      remap[i] = prog_.constPool.internInt64(e.i64Val); break;
                    case CPTag::Float32:    remap[i] = prog_.constPool.internFloat32(e.f32Val); break;
                    case CPTag::Float64:    remap[i] = prog_.constPool.internFloat64(e.f64Val); break;
                    default:                remap[i] = prog_.constPool.internTagged(e.tag, e.strVal); break;
                }
            }
            unordered_set<string> haveFn;
            for (auto& fn : prog_.functions) haveFn.insert(fn.name);
            for (auto& srcFn : mod.functions) {
                if (haveFn.count(srcFn.name)) continue;
                RFuncBC fn = srcFn;
                for (auto& ins : fn.code)
                    if (ins.cpIndex != 0xFFFFFFFFu && ins.cpIndex < remap.size())
                        ins.cpIndex = remap[ins.cpIndex];
                prog_.functions.push_back(move(fn));
            }
            unordered_set<string> haveClass;
            for (auto& ct : prog_.classTable) haveClass.insert(ct.classRef);
            for (auto& ct : mod.classTable)
                if (!haveClass.count(ct.classRef)) prog_.classTable.push_back(ct);
            for (auto& dep : mod.importedModules) pending.push_back(dep);
        }
    }

    int64_t run() {
        auto sit = fnIndex_.find("$staticInit()V");
        if (sit != fnIndex_.end()) call(prog_.functions[sit->second], {});

        auto it = fnIndex_.find(prog_.entryPointMethodRef);
        if (it == fnIndex_.end())
            throw runtime_error("RegInterp: entry point not found: " + prog_.entryPointMethodRef);
        auto* argsArr = gc_.make<ArrayObj>();
        Value argsVal; argsVal.type = VT::Array; argsVal.obj = argsArr;
        vector<Value> entryArgs;
        if (prog_.functions[it->second].maxArguments >= 1) entryArgs.push_back(argsVal);
        Value r = call(prog_.functions[it->second], entryArgs);
        runLoop();                       // let async continuations, timers and worker results finish before exiting
        gsrt::poolShutdown();
        {   // `async Task Main()`: its Task carries the outcome
            Value st, er;
            if (r.type == VT::Struct && fieldByName(r, "state", st) && toInt(st) >= 2) {
                fieldByName(r, "error", er);
                string tn = (er.type == VT::Struct && er.obj) ? static_cast<StructObj*>(er.obj)->typeName : "Exception";
                Value msg;
                string text = fieldByName(er, "Message", msg) || fieldByName(er, "message", msg) ? toDisplayString(msg) : string();
                fprintf(stderr, "Uncaught %s%s%s (in async Main)\n", tn.c_str(), text.empty() ? "" : ": ", text.c_str());
                return 1;
            }
        }
        return r.type == VT::Int ? r.i4 : (r.type == VT::Long ? r.i8 : 0);
    }

    // Invokes a GScript lambda/delegate Value (a closure struct with
    // '$fn'/'$captures' fields — see ROp::CallCallable, which now just
    // calls this) from C++. This is what lets a bound native method
    // accept a callback and invoke it later: store the Value it was
    // given, then call this on it whenever the native-side event fires.
    // Throws if callableVal isn't actually a callable.
    Value invokeCallable(const Value& callableVal, vector<Value> args) {
        auto* closure = asStruct(callableVal);
        auto fnIt = closure->fields.find("$fn");
        if (fnIt == closure->fields.end())
            throw runtime_error("RegInterp: value is not a callable (missing '$fn') — "
                                "did you try to invoke something that isn't a lambda/delegate?");
        string methodRef = unboxStr(fnIt->second);
        if (methodRef == "$resume") {                       // continuation of an awaiting async frame
            auto capIt0 = closure->fields.find("$captures");
            if (capIt0 != closure->fields.end() && capIt0->second.type == VT::Array && capIt0->second.obj) {
                auto* capArr0 = static_cast<ArrayObj*>(capIt0->second.obj);
                if (capArr0->items.size() == 1 && capArr0->items[0].obj) resumeCoro(static_cast<CoroObj*>(capArr0->items[0].obj));
            }
            return Value::null_v();
        }
        auto fit = fnIndex_.find(methodRef);
        if (fit == fnIndex_.end())
            throw runtime_error("RegInterp: closure's compiled function not found: " + methodRef);

        vector<Value> fullArgs;
        auto capIt = closure->fields.find("$captures");
        if (capIt != closure->fields.end() && capIt->second.type == VT::Array && capIt->second.obj) {
            auto* capArr = static_cast<ArrayObj*>(capIt->second.obj);
            for (auto& v : capArr->items) fullArgs.push_back(v);
        }
        for (auto& a : args) fullArgs.push_back(move(a));
        return call(prog_.functions[fit->second], move(fullArgs));
    }

    Value callByName(const string& methodRef, vector<Value> args) {
        auto it = fnIndex_.find(methodRef);
        if (it == fnIndex_.end())
            throw runtime_error("RegInterp: function not found: " + methodRef);
        return call(prog_.functions[it->second], move(args));
    }

    string takeOutput() { string s = out_.str(); out_.str(""); return s; }

    GC& gc() { return gc_; }

    Value pluginMakeString(const string& s) { return makeString(s); }
    static string pluginToDisplayString(const Value& v) { return toDisplayString(v); }
    static double pluginToDouble(const Value& v) { return toDouble(v); }
    static int64_t pluginToInt(const Value& v) { return toInt(v); }
    static bool pluginToBool(const Value& v) { return toBool(v); }
    StructObj* pluginAsStruct(const Value& v) { return asStruct(v); }
    ArrayObj* pluginAsArray(const Value& v) { return asArray(v); }
    Value pluginNewObject(const string& classSimpleName, vector<Value> ctorArgs) {
        string classRef = mangleNamespaceClass("", classSimpleName);
        auto* obj = gc_.make<StructObj>();
        obj->typeName = classSimpleName;
        Value recv; recv.type = VT::Struct; recv.obj = obj;
        vector<Value> args{recv};
        for (auto& a : ctorArgs) args.push_back(a);
        string ctorRef = classRef + "::.ctor(";
        for (size_t i = 0; i < ctorArgs.size(); ++i) ctorRef += "?";
        ctorRef += ")V";
        for (auto& fn : prog_.functions) {
            if (fn.name.rfind(classRef + "::.ctor(", 0) != 0) continue;
            auto lp = fn.name.find('('), rp = fn.name.find(')');
            string descs = fn.name.substr(lp + 1, rp - lp - 1);
            if (splitArgDescriptorsPublic(descs).size() == ctorArgs.size()) {
                call(fn, args);
                return recv;
            }
        }
        throw runtime_error("RegInterp: pluginNewObject: no constructor of '" + classSimpleName
                             + "' found for " + to_string(ctorArgs.size()) + " argument(s)");
    }
    static vector<string> splitArgDescriptorsPublic(const string& s) {
        vector<string> out; size_t i = 0;
        while (i < s.size()) {
            size_t start = i;
            if (s[i] == 'C') { while (i < s.size() && s[i] != ';') i++; if (i < s.size()) i++; }
            else if (s[i] == '[') { i++; if (i < s.size() && s[i]=='C') { while (i<s.size() && s[i]!=';') i++; if (i<s.size()) i++; } else if (i<s.size()) i++; }
            else { i++; }
            out.push_back(s.substr(start, i - start));
        }
        return out;
    }

    static int argCountFromMethodRef(const string& ref) {
        auto lp = ref.find('(');
        auto rp = ref.find(')', lp);
        if (lp == string::npos || rp == string::npos) return 0;
        return (int)splitArgDescriptorsPublic(ref.substr(lp + 1, rp - lp - 1)).size();
    }

    // A class the scripts declare as a `struct` (Vector3, Bounds ...) is a value type with its own slots: it must never be
    // registered as a NATIVE class. A native class makes `Vector3{..}` build an empty shell (0 slots), and the native
    // boundary (StructCodec) then reads slot 0 of an empty vector -> SIGSEGV in Value::toNumber. The engine used to hit this:
    // it binds a native `Vector3.Lerp`, which registered CVector3; as native. Such registrations are ignored here.
    bool scriptDeclaresStruct(const string& classRef) const {
        auto it = classByRef_.find(classRef);
        return it != classByRef_.end() && it->second->isValueType;
    }
    void registerNativeClass(const string& classRef, bool isStruct) {
        if (scriptDeclaresStruct(classRef)) return;
        nativeClasses_[classRef] = isStruct;
    }
    // ── [Export] fields ──────────────────────────────────────────────
    // A script field marked `[Export]` is offered to the host: right after the
    // script's own initializer runs (inside the constructor), the VM asks the
    // host for a value. If the host supplies one it overwrites the field; if it
    // declines (returns false) the field keeps the script's value.
    struct ExportRequest {
        string className;    // script class, e.g. "Test"
        string fieldName;    // e.g. "baseY"
        string typeName;     // declared type, e.g. "float"
        Value  self;         // the object being constructed
        Value  current;      // the script's value (initializer, or the type default)
        string key;          // optional: [Export("some.path")] -> "some.path" ("" when no argument given)
    };
    using ExportProvider = std::function<bool(const ExportRequest&, Value& out)>;
    void registerExportField(const string& className, const string& fieldName, ExportProvider p) {
        exportFields_[className + "::" + fieldName] = std::move(p);
    }
    void registerExportProvider(ExportProvider p) { exportProvider_ = std::move(p); }

    void registerNativeMethod(const string& classRef, const string& name, NativeHandler h) {
        if (scriptDeclaresStruct(classRef)) return;      // the struct's own script methods are the implementation
        nativeMethods_[classRef + "::" + name] = move(h);
    }
    void registerNativeCtor(const string& classRef, int arity, NativeHandler h) {
        nativeCtors_[classRef + "#" + to_string(arity)] = move(h);
    }
    void registerNativeField(const string& classRef, const string& fieldName,
                              NativeHandler getter, NativeHandler setter) {
        nativeFieldGetters_[classRef + "::" + fieldName] = move(getter);
        if (setter) nativeFieldSetters_[classRef + "::" + fieldName] = move(setter);
    }
    void registerNativeOperator(const string& classRef, const string& opSuffix, NativeHandler h) {
        nativeOperators_[classRef + "::operator" + opSuffix] = move(h);
    }
    void registerNativeBase(const string& derivedClassRef, const string& baseClassRef) {
        nativeBaseClasses_[derivedClassRef] = baseClassRef;
    }

    bool loadNativePlugin(const string& name) {
        if (loadedPlugins_.count(name)) return true;
        vector<string> candidates;
        if (!initClassStack_.empty()) {
            auto dit = classModuleDir_.find(initClassStack_.back());
            if (dit != classModuleDir_.end())
                candidates.push_back(dit->second + "/lib" + name + ".so");
        }
        for (auto&& c : {
            "./lib" + name + ".so",
            "lib" + name + ".so",
            moduleSearchDir_ + "/" + name + "/lib" + name + ".so",
            projectRoot_ + "/module/" + name + "/lib" + name + ".so",
            projectRoot_ + "/" + name + "/lib" + name + ".so",
            name,
        }) candidates.push_back(c);
        void* handle = nullptr;
        string lastErr;
        for (auto& path : candidates) {
            dlerror();
            handle = dlopen(path.c_str(), RTLD_NOW);
            if (handle) break;
            const char* e = dlerror();
            if (e) lastErr = e;
        }
        if (!handle) {
            string tried;
            for (size_t i = 0; i < candidates.size(); ++i) tried += (i ? ", " : "") + candidates[i];
            throw runtime_error("System::load: failed to load native plugin '" + name
                                 + "' (tried " + tried + "): " + lastErr);
        }
        dlerror();
        using InitFn = void(*)(RegInterp*);
        InitFn init = reinterpret_cast<InitFn>(dlsym(handle, "gs_lib_init"));
        const char* symErr = dlerror();
        if (symErr || !init) {
            dlclose(handle);
            throw runtime_error("System::load: plugin '" + name
                                 + "' has no exported 'gs_lib_init(RegInterp*)' entry point"
                                 + (symErr ? (string(": ") + symErr) : ""));
        }
        init(this);
        loadedPlugins_.insert(name);
        pluginHandles_.push_back(handle);
        return true;
    }

private:
    unordered_set<string> loadedPlugins_;
    vector<void*> pluginHandles_;

    struct JitFuncState {
        vector<int32_t> hotCount;
        vector<std::unique_ptr<gsjit_arm64::CompiledLoop>> compiled;
        vector<bool> attempted;
        vector<int32_t> debugCallsLogged;
    };
    unordered_map<const RFuncBC*, JitFuncState> jitState_;
    static constexpr int32_t kJitHotThreshold = 200;
    vector<int64_t> jitSlotsBuf_;
    bool jitDebugChecked_ = false;
    bool jitDebugEnabled_ = false;
    bool jitDebugOn() {
        if (!jitDebugChecked_) { jitDebugEnabled_ = getenv("GSVM_JIT_DEBUG") != nullptr; jitDebugChecked_ = true; }
        return jitDebugEnabled_;
    }
    bool jitDiagPrinted_ = false;
public:
    void setJitEnabled(bool on) { jitEnabled_ = on; }
private:
    bool jitEnabled_ = true;

    JitFuncState& jitStateFor(const RFuncBC& fn) {
        auto it = jitState_.find(&fn);
        if (it != jitState_.end()) return it->second;
        JitFuncState st;
        st.hotCount.assign(fn.code.size(), 0);
        st.compiled.resize(fn.code.size());
        st.attempted.assign(fn.code.size(), false);
        st.debugCallsLogged.assign(fn.code.size(), 0);
        return jitState_.emplace(&fn, move(st)).first->second;
    }

#if defined(__aarch64__)
    static int64_t jitTrampolineDictContainsKey(void* interpVoid, void* selfVoid, int32_t key) noexcept {
        try {
            auto* interp = static_cast<RegInterp*>(interpVoid);
            auto* self = static_cast<StructObj*>(selfVoid);
            Value found;
            bool has = interp->nativeDictFind(self, Value::fromInt(key), found);
            return has ? 1 : 0;
        } catch (...) {
            std::abort();
        }
    }

    __attribute__((noinline)) gsjit_arm64::CompiledLoop*
    jitCompileOnce(const RFuncBC& fn, JitFuncState& js, size_t jmpPc, const RInstr& jmpIns) {
        js.attempted[jmpPc] = true;
        gsjit_arm64::JitCallContext ctx;
        ctx.constPool = &prog_.constPool;
        ctx.dictContainsKeyTrampoline = reinterpret_cast<void*>(&RegInterp::jitTrampolineDictContainsKey);
        static const int64_t kDictObjTableOffset = []() -> int64_t {
            static DictObj probe;
            return (int64_t)((const char*)&probe.table - (const char*)&probe);
        }();
        ctx.dictObjTableOffset = kDictObjTableOffset;
        ctx.gsdictEntriesOffset = offsetof(GSDict, entries);
        ctx.gsdictCapacityOffset = offsetof(GSDict, capacity);
        ctx.dictEntrySize = sizeof(DictEntry);
        ctx.dictEntryHashOffset = offsetof(DictEntry, hash);
        ctx.dictEntryKeyOffset = offsetof(DictEntry, key);
        ctx.dictEntryStateOffset = offsetof(DictEntry, state);
        ctx.valueTypeOffset = offsetof(Value, type);
        ctx.valuePayloadOffset = offsetof(Value, i4);
        ctx.gsdictOccupiedTag = (int32_t)GSDICT_OCCUPIED;
        ctx.gsdictTombstoneTag = (int32_t)GSDICT_TOMBSTONE;
        ctx.valueIntTypeTag = (int32_t)VT::Int;
        auto compiled = gsjit_arm64::LoopJitCompiler::tryCompile(fn, (size_t)jmpIns.jumpTarget, jmpPc, ctx);
        auto* loop = compiled.get();
        if (getenv("GSVM_JIT_DEBUG") || !jitDiagPrinted_) {
            jitDiagPrinted_ = true;
            if (loop && loop->fn) {
                fprintf(stderr, "[jit] loop at pc=%zu..%zu: compiled and running natively\n",
                        (size_t)jmpIns.jumpTarget, jmpPc);
            } else if (loop) {
                fprintf(stderr, "[jit] loop at pc=%zu..%zu: eligible but failed to install: %s\n",
                        (size_t)jmpIns.jumpTarget, jmpPc, loop->buffer.lastError().c_str());
            } else {
                fprintf(stderr, "[jit] loop at pc=%zu..%zu: not eligible for this JIT's narrow"
                        " opcode subset (falling back to the interpreter — see gs_jit_arm64.h)\n",
                        (size_t)jmpIns.jumpTarget, jmpPc);
            }
        }
        js.compiled[jmpPc] = move(compiled);
        return loop;
    }

    __attribute__((noinline)) bool
    runCompiledLoop(gsjit_arm64::CompiledLoop* loop, JitFuncState& js, size_t jmpPc, RegView r, size_t& pc) {
        for (uint16_t slot : loop->liveInRegs) {
            if (slot >= r.size()) {
                if (getenv("GSVM_JIT_DEBUG") && js.debugCallsLogged[jmpPc] < 5) {
                    js.debugCallsLogged[jmpPc]++;
                    fprintf(stderr, "[jit] skip at pc=%zu: register slot %u is out of range (r.size()=%zu)\n",
                            jmpPc, slot, r.size());
                }
                return false;
            }
            VT t = r[slot].type;
            if (t != VT::Int && t != VT::Long) {
                if (getenv("GSVM_JIT_DEBUG") && js.debugCallsLogged[jmpPc] < 5) {
                    js.debugCallsLogged[jmpPc]++;
                    fprintf(stderr, "[jit] skip at pc=%zu: register slot %u holds VT=%d"
                            " (need Int=%d or Long=%d) — falling back to interpreter this time\n",
                            jmpPc, slot, (int)t, (int)VT::Int, (int)VT::Long);
                }
                return false;
            }
        }

        if (loop->needsDictCall) {
            if (loop->callReceiverReg >= r.size()) return false;
            const Value& recv = r[loop->callReceiverReg];
            if (recv.type != VT::Struct || !recv.obj) return false;
            auto* recvObj = static_cast<StructObj*>(recv.obj);
            if (recvObj->typeName != "Dictionary" && recvObj->typeName != "HashMap") return false;
        }

        size_t slotsSize = r.size();
        if (loop->needsDictCall) slotsSize = std::max(slotsSize, (size_t)loop->baseSaveSlotIdx + 1);
        jitSlotsBuf_.assign(slotsSize, 0);
        for (uint16_t slot : loop->liveInRegs) jitSlotsBuf_[slot] = toInt(r[slot]);
        if (loop->needsDictCall) {
            jitSlotsBuf_[loop->selfSlotIdx] = (int64_t)(intptr_t)r[loop->callReceiverReg].obj;
            jitSlotsBuf_[loop->interpSlotIdx] = (int64_t)(intptr_t)this;
        }
        int64_t itersRun = loop->fn(jitSlotsBuf_.data());
        if (jitDebugOn() && js.debugCallsLogged[jmpPc] < 5) {
            js.debugCallsLogged[jmpPc]++;
            fprintf(stderr, "[jit] native call #%d at pc=%zu completed %lld loop pass(es)%s\n",
                    js.debugCallsLogged[jmpPc], jmpPc, (long long)itersRun,
                    js.debugCallsLogged[jmpPc] == 5 ? " (further calls to this loop won't be logged)" : "");
        }
        for (uint16_t slot : loop->touchedRegs) {
            bool wasLong = r[slot].type == VT::Long;
            r[slot] = wasLong ? Value::fromLong(jitSlotsBuf_[slot]) : Value::fromInt((int32_t)jitSlotsBuf_[slot]);
        }
        pc = (size_t)loop->exitPc;
        return true;
    }
#endif

    bool tryRunJitLoop(const RFuncBC& fn, JitFuncState& js, size_t jmpPc, const RInstr& jmpIns,
                        RegView r, size_t& pc) {
#if !defined(__aarch64__)
        (void)fn; (void)js; (void)jmpPc; (void)jmpIns; (void)r; (void)pc;
        return false;
#else
        gsjit_arm64::CompiledLoop* loop;
        if (!js.attempted[jmpPc]) {
            if (++js.hotCount[jmpPc] < kJitHotThreshold) return false;
            loop = jitCompileOnce(fn, js, jmpPc, jmpIns);
        } else {
            loop = js.compiled[jmpPc].get();
        }
        if (!loop || !loop->fn) return false;
        return runCompiledLoop(loop, js, jmpPc, r, pc);
#endif
    }
    RProgBC prog_;
    GC gc_;
    vector<RegView> regFrames_;
    static constexpr size_t kRegStackCapacity = 1u << 20;
    vector<Value> regStack_;
    size_t regStackTop_ = 0;
    unordered_map<string, size_t> fnIndex_;
    unordered_map<string, ClassTableEntry*> classByRef_;
    unordered_map<string, unordered_map<string, int>> fieldSlotIndex_;
    const unordered_map<string, int>* getOrBuildFieldIndex(const string& classRef, ClassTableEntry* cte) {
        auto it = fieldSlotIndex_.find(classRef);
        if (it != fieldSlotIndex_.end()) return &it->second;
        unordered_map<string, int> idx;
        idx.reserve(cte->fields.size());
        for (size_t i = 0; i < cte->fields.size(); ++i)
            idx[cte->fields[i].name] = (int)i;
        return &fieldSlotIndex_.emplace(classRef, move(idx)).first->second;
    }

    [[noreturn]] void throwKeyNotFound() {
        Value excVal = makeBuiltinException("KeyNotFoundException", "key not found");
        throw GSException(excVal, "KeyNotFoundException: key not found", captureTrace());
    }
    [[noreturn]] void dictInternalError(const char* what) {
        throw runtime_error(string("RegInterp: native Dictionary: ") + what);
    }

    struct GCRootPinSet {
        GC& gc;
        vector<GCObject*> pinned;
        explicit GCRootPinSet(GC& g) : gc(g) {}
        GCRootPinSet(const GCRootPinSet&) = delete;
        template <class T>
        T* pin(T* obj) { if (obj) { gc.addExternalRoot(obj); pinned.push_back(obj); } return obj; }
        ~GCRootPinSet() { for (auto* o : pinned) gc.removeExternalRoot(o); }
    };

    DictObj* asDictObj(StructObj* self) {
        DictObj* d = self->asDictObjOrNull();
        if (!d) dictInternalError("receiver is not really backed by a native Dictionary table (constructed some other way?)");
        return d;
    }

    struct DictHashFn { RegInterp* self; int32_t operator()(const Value& v) const { return self->valueHash(v); } };
    struct DictEqFn   { RegInterp* self; bool operator()(const Value& a, const Value& b) const { return self->compare(ROp::CEq, a, b); } };

    Value nativeDictPut(StructObj* selfObj, const Value& key, const Value& value) {
        GCRootPinSet pins(gc_);
        pins.pin(selfObj);
        DictObj* d = asDictObj(selfObj);
        gsdictSet(d->table, key, value, DictHashFn{this}, DictEqFn{this});
        return Value::null_v();
    }

    bool nativeDictFind(StructObj* selfObj, const Value& key, Value& foundValue) {
        DictObj* d = asDictObj(selfObj);
        Value* v = gsdictFind(d->table, key, DictHashFn{this}, DictEqFn{this});
        if (!v) return false;
        foundValue = *v;
        return true;
    }

    Value nativeDictGet(StructObj* self, const Value& key) {
        Value v;
        if (nativeDictFind(self, key, v)) return v;
        throwKeyNotFound();
    }
    Value nativeDictGetOrDefault(StructObj* self, const Value& key, const Value& fallback) {
        Value v;
        if (nativeDictFind(self, key, v)) return v;
        return fallback;
    }
    Value nativeDictContainsKey(StructObj* self, const Value& key) {
        Value v;
        return Value::fromBool(nativeDictFind(self, key, v));
    }
    // Single hash+probe that returns both "found" and the value, via a
    // caller-supplied one-slot array acting as an out-param (the language
    // has no ref/out parameters). Lets a check-then-read pattern like
    // `while (!d.containsKey(x)) {...}; use(d[x]);` become one lookup
    // instead of two separate hash+probe passes over the same key.
    Value nativeDictTryGet(StructObj* selfObj, const Value& key, const Value& holderVal) {
        ArrayObj* holder = asArray(holderVal);
        if (holder->items.empty())
            dictInternalError("tryGet: outHolder array must have length >= 1");
        Value v;
        bool found = nativeDictFind(selfObj, key, v);
        if (found) holder->items[0] = v;
        return Value::fromBool(found);
    }

    Value nativeDictRemove(StructObj* selfObj, const Value& key) {
        DictObj* d = asDictObj(selfObj);
        return Value::fromBool(gsdictRemove(d->table, key, DictHashFn{this}, DictEqFn{this}));
    }

    Value nativeDictSize(StructObj* selfObj)    { return Value::fromInt((int32_t)asDictObj(selfObj)->table.size); }
    Value nativeDictIsEmpty(StructObj* selfObj) { return Value::fromBool(asDictObj(selfObj)->table.size == 0); }
    // Pre-sizes the table so it can hold `wanted` entries without any
    // further gsdictRehash() calls. A dict grown from empty by repeated
    // doubling (16 -> 32 -> 64 -> ...) up to N entries pays for a full
    // malloc+copy+free of the backing array at every one of those ~log2(N)
    // steps — for N ~= 1,000,000 that's ~17 rehashes, the last few of
    // which move tens of MB each. Calling this once up front replaces
    // that whole cascade with a single allocation.
    Value nativeDictEnsureCapacity(StructObj* selfObj, int64_t wanted) {
        DictObj* d = asDictObj(selfObj);
        if (wanted <= 0) return Value::null_v();
        // table must stay at >=4/3 the live entry count (see gsdictMaybeGrow's
        // 3/4 load-factor check) and capacity must stay a power of two,
        // since gsdictFind/-Set/-Remove mask the hash with (capacity - 1).
        uint64_t needCap = 16;
        while (needCap < ((uint64_t)wanted * 4 + 2) / 3) needCap *= 2;
        if (needCap <= d->table.capacity) return Value::null_v();
        if (d->table.capacity == 0) {
            gsdictAllocate(d->table, (uint32_t)needCap);
        } else {
            gsdictRehash(d->table, (uint32_t)needCap);
        }
        return Value::null_v();
    }
    Value nativeDictClear(StructObj* selfObj) {
        gsdictFree(asDictObj(selfObj)->table);
        return Value::null_v();
    }

    Value nativeDictEntriesSnapshot(StructObj* selfObj) {
        GCRootPinSet pins(gc_);
        pins.pin(selfObj);
        DictObj* d = asDictObj(selfObj);
        static const string kTupleRef = "CTuple;";
        auto cit = classByRef_.find(kTupleRef);
        if (cit == classByRef_.end()) dictInternalError("Tuple class not found");
        auto* fieldIndex = getOrBuildFieldIndex(kTupleRef, cit->second);
        auto elIt = fieldIndex->find("Elements");
        if (elIt == fieldIndex->end()) dictInternalError("Tuple class missing elements field");
        int elementsSlot = elIt->second;

        auto* out = pins.pin(gc_.make<ArrayObj>());
        out->items.reserve(d->table.size);
        for (uint32_t i = 0; i < d->table.capacity; ++i) {
            DictEntry& e = d->table.entries[i];
            if (e.state != GSDICT_OCCUPIED) continue;
            auto* pair = pins.pin(gc_.make<ArrayObj>());
            pair->items.push_back(e.key);
            pair->items.push_back(e.value);
            auto* tuple = gc_.make<StructObj>();
            tuple->typeName = "Tuple";
            tuple->fieldIndex = fieldIndex;
            tuple->slots.assign(cit->second->fields.size(), Value());
            if ((size_t)elementsSlot < tuple->slots.size())
                tuple->slots[elementsSlot] = Value::fromObj(pair, VT::Array);
            out->items.push_back(Value::fromObj(tuple, VT::Struct));
        }
        return Value::fromObj(out, VT::Array);
    }

    void registerNativeDictionaryMethods() {
        string dictRef = mangleNamespaceClass("", "Dictionary");
        registerNativeMethod(dictRef, "Put", [this](vector<Value>& args) -> Value {
            if (args.size() < 3) dictInternalError("put: wrong arg count");
            return nativeDictPut(asStruct(args[0]), args[1], args[2]);
        });
        registerNativeMethod(dictRef, "Get", [this](vector<Value>& args) -> Value {
            if (args.size() < 2) dictInternalError("Get: wrong arg count");
            return nativeDictGet(asStruct(args[0]), args[1]);
        });
        registerNativeMethod(dictRef, "GetOrDefault", [this](vector<Value>& args) -> Value {
            if (args.size() < 3) dictInternalError("getOrDefault: wrong arg count");
            return nativeDictGetOrDefault(asStruct(args[0]), args[1], args[2]);
        });
        registerNativeMethod(dictRef, "ContainsKey", [this](vector<Value>& args) -> Value {
            if (args.size() < 2) dictInternalError("containsKey: wrong arg count");
            return nativeDictContainsKey(asStruct(args[0]), args[1]);
        });
        registerNativeMethod(dictRef, "Remove", [this](vector<Value>& args) -> Value {
            if (args.size() < 2) dictInternalError("remove: wrong arg count");
            return nativeDictRemove(asStruct(args[0]), args[1]);
        });
        registerNativeMethod(dictRef, "Size", [this](vector<Value>& args) -> Value {
            if (args.empty()) dictInternalError("size: wrong arg count");
            return nativeDictSize(asStruct(args[0]));
        });
        registerNativeMethod(dictRef, "IsEmpty", [this](vector<Value>& args) -> Value {
            if (args.empty()) dictInternalError("isEmpty: wrong arg count");
            return nativeDictIsEmpty(asStruct(args[0]));
        });
        registerNativeMethod(dictRef, "Clear", [this](vector<Value>& args) -> Value {
            if (args.empty()) dictInternalError("clear: wrong arg count");
            return nativeDictClear(asStruct(args[0]));
        });
        registerNativeMethod(dictRef, "operatorIndexGet", [this](vector<Value>& args) -> Value {
            if (args.size() < 2) dictInternalError("operatorIndexGet: wrong arg count");
            return nativeDictGet(asStruct(args[0]), args[1]);
        });
        registerNativeMethod(dictRef, "operatorIndexSet", [this](vector<Value>& args) -> Value {
            if (args.size() < 3) dictInternalError("operatorIndexSet: wrong arg count");
            return nativeDictPut(asStruct(args[0]), args[1], args[2]);
        });
        registerNativeMethod(dictRef, "EntriesSnapshot", [this](vector<Value>& args) -> Value {
            if (args.empty()) dictInternalError("entriesSnapshot: wrong arg count");
            return nativeDictEntriesSnapshot(asStruct(args[0]));
        });
        registerNativeMethod(dictRef, "EnsureCapacity", [this](vector<Value>& args) -> Value {
            if (args.size() < 2) dictInternalError("ensureCapacity: wrong arg count");
            return nativeDictEnsureCapacity(asStruct(args[0]), toInt(args[1]));
        });
        registerNativeMethod(dictRef, "TryGet", [this](vector<Value>& args) -> Value {
            if (args.size() < 3) dictInternalError("tryGet: wrong arg count");
            return nativeDictTryGet(asStruct(args[0]), args[1], args[2]);
        });
    }

    unordered_map<string, string> classModuleDir_;

    vector<string> initClassStack_;

    unordered_set<string> classInitialized_;

    void ensureClassInitialized(const string& classRef) {
        if (classInitialized_.count(classRef)) return;
        classInitialized_.insert(classRef);
        auto cit = classByRef_.find(classRef);
        if (cit == classByRef_.end() || cit->second->staticInitMethodRef.empty()) return;
        auto fit = fnIndex_.find(cit->second->staticInitMethodRef);
        if (fit != fnIndex_.end()) {
            initClassStack_.push_back(classRef);
            try { call(prog_.functions[fit->second], {}); }
            catch (...) { initClassStack_.pop_back(); throw; }
            initClassStack_.pop_back();
        }
    }
    unordered_map<string, Value> staticFields_;
    std::ostringstream out_;

    unordered_map<string, bool> nativeClasses_;
    unordered_map<string, NativeHandler> nativeMethods_;
    unordered_map<string, ExportProvider> exportFields_;
    ExportProvider exportProvider_;
    unordered_map<string, NativeHandler> nativeCtors_;
    unordered_map<string, NativeHandler> nativeFieldGetters_, nativeFieldSetters_;
    unordered_map<string, NativeHandler> nativeOperators_;
    unordered_map<string, string> nativeBaseClasses_;

    vector<vector<Value>> nativeArgsPool_;
    size_t nativeArgsDepth_ = 0;
    vector<Value>& acquireNativeArgs() {
        if (nativeArgsDepth_ >= nativeArgsPool_.size()) nativeArgsPool_.emplace_back();
        auto& a = nativeArgsPool_[nativeArgsDepth_];
        a.clear();
        nativeArgsDepth_++;
        return a;
    }
    void releaseNativeArgs() { nativeArgsDepth_--; }
    struct NativeArgsScope {
        RegInterp* self;
        vector<Value>& args;
        explicit NativeArgsScope(RegInterp* s) : self(s), args(s->acquireNativeArgs()) {}
        ~NativeArgsScope() { self->releaseNativeArgs(); }
        NativeArgsScope(const NativeArgsScope&) = delete;
    };

    static string fieldNameFromRef(const string& fieldRef) {
        auto cc = fieldRef.rfind("::");
        auto op = fieldRef.rfind('(');
        if (cc == string::npos || op == string::npos || op <= cc + 2) return fieldRef;
        return fieldRef.substr(cc + 2, op - (cc + 2));
    }
    static string classRefFromMethodRef(const string& methodRef) {
        auto cc = methodRef.find("::");
        return cc == string::npos ? "" : methodRef.substr(0, cc);
    }
    static string methodNameFromRef(const string& methodRef) {
        auto cc = methodRef.find("::");
        auto op = methodRef.find('(');
        if (cc == string::npos) {
            return op == string::npos ? methodRef : methodRef.substr(0, op);
        }
        if (op == string::npos || op <= cc + 2) return methodRef;
        return methodRef.substr(cc + 2, op - (cc + 2));
    }
    static string classSimpleName(const string& classRef) {
        string s = classRef;
        if (!s.empty() && s.front() == 'C') s.erase(0, 1);
        if (!s.empty() && s.back() == ';') s.pop_back();
        auto slash = s.rfind('/');
        return slash == string::npos ? s : s.substr(slash + 1);
    }

    // ---- value types (`struct`): zero value, copy ----
    // A static field has no slot value in an instance / struct (statics live in the class, not the object). The slot
    // position is kept so field indices do not move, but it must NOT be given a default value: for a struct that has a
    // static field of its own type (`static Vector3 Zero`) building the default recursed forever (stack overflow).
    static bool isStaticFieldEntry(const FieldTableEntry& f) { return (f.flags & (uint32_t)MethodFlags::Static) != 0; }
    bool isValueTypeRef(const string& ref) const { auto it = classByRef_.find(ref); return it != classByRef_.end() && it->second->isValueType; }
    Value newZeroStruct(const string& classRef) {
        auto cit = classByRef_.find(classRef);
        if (cit == classByRef_.end()) return Value::null_v();
        ClassTableEntry* cte = cit->second;
        StructObj* obj = gc_.make<StructObj>();
        gc_.addExternalRoot(obj);                                  // nested struct fields allocate: keep obj alive meanwhile
        obj->typeName = classSimpleName(classRef);
        obj->isValueType = true;
        obj->fieldIndex = getOrBuildFieldIndex(classRef, cte);
        obj->slots.reserve(cte->fields.size());
        for (auto& f : cte->fields) obj->slots.push_back(isStaticFieldEntry(f) ? Value::null_v() : defaultForDescriptor(f.typeDescriptor));
        gc_.removeExternalRoot(obj);
        Value v; v.type = VT::Struct; v.obj = obj;
        return v;
    }
    Value copyValue(const Value& v) {
        if (v.type != VT::Struct || !v.obj) return v;
        auto* src = static_cast<StructObj*>(v.obj);
        if (!src->isValueType) return v;
        StructObj* obj = gc_.make<StructObj>();
        gc_.addExternalRoot(obj);
        obj->typeName = src->typeName;
        obj->isValueType = true;
        obj->fieldIndex = src->fieldIndex;
        obj->fields = src->fields;
        obj->slots.reserve(src->slots.size());
        for (auto& sv : src->slots) obj->slots.push_back(copyValue(sv));          // nested structs are copied too
        gc_.removeExternalRoot(obj);
        Value r; r.type = VT::Struct; r.obj = obj;
        return r;
    }
    Value defaultForDescriptor(const string& desc) {
        if (desc.size() == 1) {
            switch (desc[0]) {
                case 'I': return Value::fromInt((int32_t)0);
                case 'J': return Value::fromLong((int64_t)0);
                case 'F': return Value::fromFloat(0.f);
                case 'D': return Value::fromDouble(0.0);
                case 'Z': return Value::fromBool(false);
                case 'C': return Value::fromChar(0);
                case 'B': return Value::fromByte(0);
                case 'S': return Value::fromShort(0);
                case 'U': return Value::fromUInt((uint32_t)0);
                case 'W': return Value::fromUInt64((uint64_t)0);
                default: break;
            }
        }
        if (desc.size() > 1 && isValueTypeRef(desc)) return newZeroStruct(desc);
        return Value::null_v();
    }

    struct TraceFrame { const string* methodName; uint32_t line{0}; };
    vector<TraceFrame> callStack_;

    int maxCallDepth_ = 1000;
public:
    void setMaxCallDepth(int d) { maxCallDepth_ = d; }

    // ---- ENGINE PATCH: build / read script `struct` values from native code (Runtime/StructCodec.h) --------------
    // A host function that returns a Vector3 (a G# `struct`) cannot wrap a C++ object: the value IS a StructObj whose slots
    // are the fields, in declaration order. hostStruct() finds the struct by its simple name; hostNewStruct() returns its zero
    // value. Fill it through slots (nested structs are already allocated inside the zero value, so filling allocates nothing
    // and the garbage collector cannot run in the middle).
    struct HostStruct {
        string ref;
        const unordered_map<string, int>* fieldIndex = nullptr;
        bool ok() const { return fieldIndex != nullptr; }
        int slot(const char* field) const { auto it = fieldIndex->find(field); return it == fieldIndex->end() ? -1 : it->second; }
    };
    HostStruct hostStruct(const string& simpleName) {
        HostStruct h;
        for (auto& kv : classByRef_)
            if (kv.second->isValueType && classSimpleName(kv.first) == simpleName) {
                h.ref = kv.first; h.fieldIndex = getOrBuildFieldIndex(kv.first, kv.second); break;
            }
        return h;
    }
    Value hostNewStruct(const HostStruct& h) { return h.ok() ? newZeroStruct(h.ref) : Value::null_v(); }
    // ENGINE PATCH: the merged program (own code + every imported module / package): the host indexes classes and methods from it
    const RProgBC& program() const { return prog_; }
private:

    static string methodRefToDisplay(const string& methodRef) {
        auto cc = methodRef.find("::");
        auto op = methodRef.find('(');
        string classPart = cc == string::npos ? "" : methodRef.substr(0, cc);
        string namePart = cc == string::npos
            ? (op == string::npos ? methodRef : methodRef.substr(0, op))
            : (op == string::npos || op <= cc + 2 ? methodRef.substr(cc + 2) : methodRef.substr(cc + 2, op - cc - 2));
        if (!classPart.empty() && classPart.front() == 'C') classPart.erase(0, 1);
        if (!classPart.empty() && classPart.back() == ';') classPart.pop_back();
        for (auto& c : classPart) if (c == '/') c = '.';
        return classPart.empty() ? namePart : (classPart + "." + namePart);
    }
    vector<string> captureTrace() const {
        vector<string> out;
        out.reserve(callStack_.size());
        for (auto it = callStack_.rbegin(); it != callStack_.rend(); ++it)
            out.push_back("at " + methodRefToDisplay(*it->methodName) + "(line " + to_string(it->line) + ")");
        return out;
    }

    Value call(const RFuncBC& fn, vector<Value> args) {
        if (isResumable(fn)) return startResumable(fn, move(args));
        if ((int)callStack_.size() >= maxCallDepth_) {
            string desc = "call depth exceeded " + to_string(maxCallDepth_)
                        + " — likely infinite or excessively deep recursion";
            Value excVal = makeBuiltinException("StackOverflowError", desc);
            throw GSException(excVal, "StackOverflowError: " + desc, captureTrace());
        }
        callStack_.push_back({&fn.name, 0});
        size_t base = regStackTop_;
        bool onArena = (base + fn.maxRegisters <= regStack_.size());
        vector<Value> heapRegs;
        RegView regs;
        if (onArena) {
            regStackTop_ = base + fn.maxRegisters;
            regs = RegView{regStack_.data() + base, fn.maxRegisters};
            size_t argCount = min(args.size(), regs.size());
            for (size_t i = argCount; i < regs.size(); ++i) regs[i] = Value();
        } else {
            heapRegs.assign(fn.maxRegisters, Value());
            regs = RegView{heapRegs.data(), heapRegs.size()};
        }
        for (size_t i = 0; i < args.size() && i < regs.size(); ++i) regs[i] = move(args[i]);
        regFrames_.push_back(regs);
        try {
            Value result = exec(fn, regs);
            if (onArena) regStackTop_ = base;
            regFrames_.pop_back();
            callStack_.pop_back();
            return result;
        } catch (...) {
            if (onArena) regStackTop_ = base;
            regFrames_.pop_back();
            callStack_.pop_back();
            throw;
        }
    }

    Value call(const RFuncBC& fn, const RInstr& ins, RegView callerRegs) {
        if (isResumable(fn)) {
            vector<Value> av; av.reserve(ins.callArgs.size());
            for (uint16_t r : ins.callArgs) av.push_back(callerRegs[r]);
            return startResumable(fn, move(av));
        }
        if ((int)callStack_.size() >= maxCallDepth_) {
            string desc = "call depth exceeded " + to_string(maxCallDepth_)
                        + " — likely infinite or excessively deep recursion";
            Value excVal = makeBuiltinException("StackOverflowError", desc);
            throw GSException(excVal, "StackOverflowError: " + desc, captureTrace());
        }
        callStack_.push_back({&fn.name, 0});
        size_t base = regStackTop_;
        bool onArena = (base + fn.maxRegisters <= regStack_.size());
        vector<Value> heapRegs;
        RegView regs;
        size_t argCount = min(ins.callArgs.size(), (size_t)fn.maxRegisters);
        if (onArena) {
            regStackTop_ = base + fn.maxRegisters;
            regs = RegView{regStack_.data() + base, fn.maxRegisters};
            for (size_t i = argCount; i < regs.size(); ++i) regs[i] = Value();
        } else {
            heapRegs.assign(fn.maxRegisters, Value());
            regs = RegView{heapRegs.data(), heapRegs.size()};
        }
        for (size_t i = 0; i < ins.callArgs.size() && i < regs.size(); ++i)
            regs[i] = callerRegs[ins.callArgs[i]];
        regFrames_.push_back(regs);
        try {
            Value result = exec(fn, regs);
            if (onArena) regStackTop_ = base;
            regFrames_.pop_back();
            callStack_.pop_back();
            return result;
        } catch (...) {
            if (onArena) regStackTop_ = base;
            regFrames_.pop_back();
            callStack_.pop_back();
            throw;
        }
    }

    bool tryBuiltinInstanceMethod(const Value& self, const string& method,
                                   const vector<Value>& args, Value& out) {
        if (self.type == VT::Array && self.obj) {
            if (method == "Length") {
                out = Value::fromInt((int64_t)static_cast<ArrayObj*>(self.obj)->items.size());
                return true;
            }
        }
        if (self.type == VT::String || self.type == VT::CString) {
            const string s = unboxStr(self);
            if (method == "ToInt")    { out = Value::fromInt((int64_t)strtoll(s.c_str(), nullptr, 10)); return true; }
            if (method == "ToLong")  { out = Value::fromLong((int64_t)strtoll(s.c_str(), nullptr, 10)); return true; }
            if (method == "ToFloat") { out = Value::fromFloat(strtof(s.c_str(), nullptr)); return true; }
            if (method == "ToDouble"){ out = Value::fromDouble(strtod(s.c_str(), nullptr)); return true; }
            if (method == "ToBool") { out = Value::fromBool(s == "true"); return true; }
            if (method == "Length") { out = Value::fromInt((int64_t)s.size()); return true; }
            if (method == "ToString") { out = self; return true; }
            if (method == "Trim")    { size_t a=s.find_first_not_of(" \t\r\n"), b=s.find_last_not_of(" \t\r\n");
                                       out = makeString(a==string::npos ? "" : s.substr(a,b-a+1)); return true; }
            if (method == "ToUpper") {
                string r2 = s; for (auto& c : r2) c = toupper((unsigned char)c); out = makeString(r2); return true;
            }
            if (method == "ToLower") {
                string r2 = s; for (auto& c : r2) c = tolower((unsigned char)c); out = makeString(r2); return true;
            }
            if (method == "Contains" && !args.empty())   { out = Value::fromBool(s.find(toDisplayString(args[0])) != string::npos); return true; }
            if (method == "StartsWith" && !args.empty()) { string p = toDisplayString(args[0]); out = Value::fromBool(s.rfind(p,0)==0); return true; }
            if (method == "EndsWith" && !args.empty())   { string p = toDisplayString(args[0]);
                                       out = Value::fromBool(p.size()<=s.size() && s.compare(s.size()-p.size(),p.size(),p)==0); return true; }
            if (method == "IsEmpty") { out = Value::fromBool(s.empty()); return true; }
            if (method == "CharAt" && !args.empty()) {
                int64_t idx = toInt(args[0]);
                if (idx < 0 || (size_t)idx >= s.size())
                    throw runtime_error("String index out of bounds: " + to_string(idx));
                out = Value::fromChar((uint16_t)(unsigned char)s[(size_t)idx]);
                return true;
            }
            if (method == "Substring" && !args.empty()) {
                int64_t start = toInt(args[0]);
                int64_t end = args.size() > 1 ? toInt(args[1]) : (int64_t)s.size();
                if (start < 0 || end < start || (size_t)end > s.size())
                    throw runtime_error("String substring index out of bounds");
                out = makeString(s.substr((size_t)start, (size_t)(end - start)));
                return true;
            }
            if (method == "IndexOf" && !args.empty()) {
                string needle = toDisplayString(args[0]);
                size_t from = args.size() > 1 ? (size_t)toInt(args[1]) : 0;
                auto pos = s.find(needle, from);
                out = Value::fromInt(pos == string::npos ? -1 : (int64_t)pos);
                return true;
            }
            if (method == "LastIndexOf" && !args.empty()) {
                string needle = toDisplayString(args[0]);
                auto pos = s.rfind(needle);
                out = Value::fromInt(pos == string::npos ? -1 : (int64_t)pos);
                return true;
            }
            if (method == "Replace" && args.size() >= 2) {
                string from = toDisplayString(args[0]), to = toDisplayString(args[1]);
                string r2 = s;
                if (!from.empty()) {
                    size_t pos = 0;
                    while ((pos = r2.find(from, pos)) != string::npos) {
                        r2.replace(pos, from.size(), to);
                        pos += to.size();
                    }
                }
                out = makeString(r2);
                return true;
            }
            if (method == "Split" && !args.empty()) {
                string delim = toDisplayString(args[0]);
                auto* arr = gc_.make<ArrayObj>();
                if (delim.empty()) { arr->items.push_back(makeString(s)); }
                else {
                    size_t pos = 0, prev = 0;
                    while ((pos = s.find(delim, prev)) != string::npos) {
                        arr->items.push_back(makeString(s.substr(prev, pos - prev)));
                        prev = pos + delim.size();
                    }
                    arr->items.push_back(makeString(s.substr(prev)));
                }
                Value v; v.type = VT::Array; v.obj = arr;
                out = v;
                return true;
            }
            if (method == "CompareTo" && !args.empty()) {
                string o = toDisplayString(args[0]);
                out = Value::fromInt(s < o ? -1 : (s > o ? 1 : 0));
                return true;
            }
            if (method == "Equals" && !args.empty()) {
                out = Value::fromBool(s == toDisplayString(args[0]));
                return true;
            }
        }
        if (isFloaty(self) || self.type == VT::Int || self.type == VT::Long
            || self.type == VT::Bool || self.type == VT::Boolean) {
            if (method == "ToString") { out = makeString(toDisplayString(self)); return true; }
        }
        return false;
    }

    bool tryBuiltinCall(const string& classRef, const string& member,
                        const vector<Value>& args, Value& out) {
        if (classRef.empty() && member == "str") {
            out = makeString(args.empty() ? "" : toDisplayString(args[0]));
            return true;
        }
        string cls = classSimpleName(classRef);
        static const unordered_set<string> builtinExcTypes = {
            "Exception", "ArithmeticException", "DivisionByZeroException",
            "NullReferenceException", "IndexOutOfBoundsException", "NumberFormatException"
        };
        if (builtinExcTypes.count(cls) && member == ".ctor" && !args.empty()) {
            auto* obj = asStruct(args[0]);
            obj->fields["Message"] = args.size() > 1 ? args[1] : makeString("");
            out = Value::null_v();
            return true;
        }
        if (cls == "Object" && member == "GetClassName" && !args.empty()
            && args[0].type == VT::Struct && args[0].obj) {
            out = makeString(static_cast<StructObj*>(args[0].obj)->typeName);
            return true;
        }
        if (cls == "System") {
            if (member == "__ExportField" && args.size() >= 4) {
                applyExportedField(args);
                out = Value::null_v();
                return true;
            }
            if (member == "Println") {
                { string line = (args.empty() ? string() : toDisplayString(args[0])) + "\n";
                  if (!isWorker_) out_ << line;
                  std::cout << line; }
                out = Value::null_v();
                return true;
            }
            if (member == "Print") {
                { string text = args.empty() ? string() : toDisplayString(args[0]);
                  if (!isWorker_) out_ << text;
                  std::cout << text; }
                out = Value::null_v();
                return true;
            }
            if (member == "version") { out = makeString("11.22.0-regvm-phase3"); return true; }
            if (member == "__CopyVal" && !args.empty()) { out = copyValue(args[0]); return true; }
            if (member == "__FillStructs" && args.size() >= 2 && args[0].type == VT::Array) {
                string want = toDisplayString(args[1]), ref;
                for (auto& kv : classByRef_) if (kv.second->isValueType && classSimpleName(kv.first) == want) { ref = kv.first; break; }
                if (!ref.empty()) {
                    auto* arr = asArray(args[0]);
                    for (auto& it : arr->items) if (it.type == VT::Null) it = newZeroStruct(ref);
                }
                out = Value::null_v();
                return true;
            }
            if (member == "HashOf" && !args.empty()) {
                out = Value::fromInt(valueHash(args[0]));
                return true;
            }
            if (member == "TimeMilli") {
                using namespace std::chrono;
                out = Value::fromLong((int64_t)duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count());
                return true;
            }
            if (member == "Input") {
                if (!args.empty()) {
                    string prompt = toDisplayString(args[0]);
                    out_ << prompt;
                    std::cout << prompt;
                    std::cout.flush();
                }
                string line;
                std::getline(std::cin, line);
                out = makeString(line);
                return true;
            }
            if (member == "Exit") {
                std::exit(args.empty() ? 0 : (int)toDouble(args[0]));
            }
            if (member == "load") {
                if (args.empty())
                    throw runtime_error("System::load: expected a library name argument");
                string name = toDisplayString(args[0]);
                out = Value::fromBool(loadNativePlugin(name));
                return true;
            }
        }
        if (cls == "Math" && member == "PI") { out = Value::fromDouble(M_PI); return true; }
        if (cls == "Math" && member == "E")  { out = Value::fromDouble(M_E);  return true; }
        if (cls == "Math" && !args.empty()) {
            double a = toDouble(args[0]);
            if (member == "Sqrt")  { out = Value::fromDouble(sqrt(a));  return true; }
            if (member == "Floor") { out = Value::fromDouble(floor(a)); return true; }
            if (member == "Ceil")  { out = Value::fromDouble(ceil(a));  return true; }
            if (member == "Abs")   { out = Value::fromDouble(fabs(a));  return true; }
            if (member == "Pow" && args.size() >= 2) { out = Value::fromDouble(pow(a, toDouble(args[1]))); return true; }
            if (member == "Sin")   { out = Value::fromDouble(sin(a));   return true; }
            if (member == "Cos")   { out = Value::fromDouble(cos(a));   return true; }
            if (member == "Tan")   { out = Value::fromDouble(tan(a));   return true; }
            if (member == "Asin")  { out = Value::fromDouble(asin(a));  return true; }
            if (member == "Acos")  { out = Value::fromDouble(acos(a));  return true; }
            if (member == "Atan")  { out = Value::fromDouble(atan(a));  return true; }
            if (member == "Atan2" && args.size() >= 2) { out = Value::fromDouble(atan2(a, toDouble(args[1]))); return true; }
            if (member == "Log")   { out = Value::fromDouble(log(a));   return true; }
            if (member == "Log10") { out = Value::fromDouble(log10(a)); return true; }
            if (member == "Log2")  { out = Value::fromDouble(log2(a));  return true; }
            if (member == "Exp")   { out = Value::fromDouble(exp(a));   return true; }
            if (member == "Cbrt")  { out = Value::fromDouble(cbrt(a));  return true; }
            if (member == "Round") { out = Value::fromDouble(floor(a + 0.5)); return true; }
            if (member == "Sign")  { out = Value::fromDouble(a > 0 ? 1.0 : (a < 0 ? -1.0 : 0.0)); return true; }
            if (member == "ToRadians") { out = Value::fromDouble(a * (M_PI / 180.0)); return true; }
            if (member == "ToDegrees") { out = Value::fromDouble(a * (180.0 / M_PI)); return true; }
            if (member == "Hypot" && args.size() >= 2) { out = Value::fromDouble(hypot(a, toDouble(args[1]))); return true; }
            if (member == "Min" && args.size() >= 2) { out = Value::fromDouble(a < toDouble(args[1]) ? a : toDouble(args[1])); return true; }
            if (member == "Max" && args.size() >= 2) { out = Value::fromDouble(a > toDouble(args[1]) ? a : toDouble(args[1])); return true; }
            if (member == "Clamp" && args.size() >= 3) {
                double lo = toDouble(args[1]), hi = toDouble(args[2]);
                out = Value::fromDouble(a < lo ? lo : (a > hi ? hi : a));
                return true;
            }
        }
        return false;
    }

    static int32_t valueHash(const Value& v) {
        switch (v.type) {
            case VT::Null: return 0;
            case VT::Bool: case VT::Boolean: return v.bval ? 1231 : 1237;
            case VT::Byte: return (int32_t)v.i1;
            case VT::Short: return (int32_t)v.i2;
            case VT::Char: return (int32_t)v.u2;
            case VT::Int: return v.i4;
            case VT::UInt: return (int32_t)v.u4;
            case VT::Long: return (int32_t)(v.i8 ^ (v.i8 >> 32));
            case VT::UInt64: return (int32_t)(v.u8 ^ (v.u8 >> 32));
            case VT::Float: { uint32_t bits; float f = v.f4; memcpy(&bits, &f, 4); return (int32_t)bits; }
            case VT::Double: case VT::Number: {
                uint64_t bits; double d = v.f8; memcpy(&bits, &d, 8);
                return (int32_t)(bits ^ (bits >> 32));
            }
            case VT::String: case VT::CString: {
                int32_t h = 0;
                for (unsigned char c : v.auxStr()) h = h * 31 + (int32_t)c;
                return h;
            }
            case VT::Struct:
                return (int32_t)(size_t)v.obj ^ (int32_t)((size_t)v.obj >> 32);
            default:
                return (int32_t)(size_t)v.obj ^ (int32_t)((size_t)v.obj >> 32);
        }
    }
public:
    static string toDisplayString(const Value& v) {
        switch (v.type) {
            case VT::Int: return to_string(v.i4);
            case VT::Long: return to_string(v.i8);
            case VT::Short: return to_string(v.i2);
            case VT::Byte: return to_string((int)v.i1);
            case VT::UInt: return to_string(v.u4);
            case VT::UInt64: return to_string(v.u8);
            case VT::Float: return to_string(v.f4);
            case VT::Double: case VT::Number: return to_string(v.f8);
            case VT::Bool: case VT::Boolean: return v.bval ? "true" : "false";
            case VT::String: case VT::CString: return v.auxStr();
            case VT::Char: return string(1, (char)(uint8_t)v.u2);
            case VT::Null: return "null";
            case VT::Struct: return "<object>";
            default: return "<object>";
        }
    }
private:
    static double toDouble(const Value& v) {
        switch (v.type) {
            case VT::Int: return v.i4;   case VT::Long: return (double)v.i8;
            case VT::Byte: return v.i1;  case VT::Short: return v.i2;
            case VT::Char: return v.u2;  case VT::UInt: return v.u4;
            case VT::UInt64: return (double)v.u8;
            case VT::Float: return v.f4; case VT::Double: case VT::Number: return v.f8;
            case VT::Bool: case VT::Boolean: return v.bval;
            default: return 0;
        }
    }
    static int64_t toInt(const Value& v) {
        switch (v.type) {
            case VT::Int: return v.i4;   case VT::Long: return v.i8;
            case VT::Byte: return v.i1;  case VT::Short: return v.i2;
            case VT::Char: return v.u2;  case VT::UInt: return v.u4;
            case VT::UInt64: return (int64_t)v.u8;
            case VT::Float: return (int64_t)v.f4; case VT::Double: case VT::Number: return (int64_t)v.f8;
            case VT::Bool: case VT::Boolean: return v.bval;
            default: return 0;
        }
    }
    static bool toBool(const Value& v) {
        switch (v.type) {
            case VT::Bool: case VT::Boolean: return v.bval != 0;
            case VT::Int: return v.i4 != 0; case VT::Long: return v.i8 != 0;
            case VT::Byte: return v.i1 != 0; case VT::Short: return v.i2 != 0;
            case VT::Char: return v.u2 != 0; case VT::UInt: return v.u4 != 0;
            case VT::UInt64: return v.u8 != 0;
            case VT::Float: return v.f4 != 0; case VT::Double: case VT::Number: return v.f8 != 0;
            case VT::Null: return false;
            default: return true;
        }
    }
    static bool isFloaty(const Value& v) { return v.type == VT::Double || v.type == VT::Float || v.type == VT::Number; }
    static bool isPlainIntegral(VT t) {
        return t == VT::Int || t == VT::Long || t == VT::UInt || t == VT::UInt64
            || t == VT::Byte || t == VT::Short || t == VT::Char || t == VT::Bool || t == VT::Boolean;
    }
    static bool isNativeBound(const Value& v) {
        return v.type == VT::Struct && v.obj && static_cast<StructObj*>(v.obj)->hasNativePayload();
    }
    static const char* opSuffixFor(ROp op) {
        switch (op) {
            case ROp::Add: return "Add"; case ROp::Sub: return "Sub";
            case ROp::Mul: return "Mul"; case ROp::Div: return "Div"; case ROp::Mod: return "Mod";
            case ROp::CEq: return "Eq";  case ROp::CNe: return "Ne";
            case ROp::CLt: return "Lt";  case ROp::CLe: return "Le";
            case ROp::CGt: return "Gt";  case ROp::CGe: return "Ge";
            default: return "?";
        }
    }
    bool tryNativeOperator(ROp op, const Value& l, const Value& r, Value& out) {
        if (!isNativeBound(l)) return false;
        string classRef = mangleNamespaceClass("", static_cast<StructObj*>(l.obj)->typeName);
        auto it = nativeOperators_.find(classRef + "::operator" + opSuffixFor(op));
        if (it == nativeOperators_.end()) return false;
        vector<Value> args{l, r};
        out = it->second(args);
        return true;
    }

    Value arith(ROp op, const Value& l, const Value& r) {
        // Fast, common path first: two plain ints never satisfy
        // isNativeBound() (that requires a Struct with a native payload),
        // so checking this before tryNativeOperator is behavior-identical
        // and skips a call+branch on every arithmetic op in the VM.
        if (l.type == VT::Int && r.type == VT::Int) {
            int32_t a = l.i4, b = r.i4;
            switch (op) {
                case ROp::Add: return Value::fromInt(a + b);
                case ROp::Sub: return Value::fromInt(a - b);
                case ROp::Mul: return Value::fromInt(a * b);
                case ROp::Div: if (b == 0) throw runtime_error("RegInterp: division by zero"); return Value::fromInt(a / b);
                case ROp::Mod: if (b == 0) throw runtime_error("RegInterp: division by zero"); return Value::fromInt(a % b);
                default: break;
            }
        }
        Value native;
        if (tryNativeOperator(op, l, r, native)) return native;
        if (op == ROp::Add && (l.type == VT::String || l.type == VT::CString ||
                                r.type == VT::String || r.type == VT::CString)) {
            return makeString(toDisplayString(l) + toDisplayString(r));
        }
        bool eitherDouble = l.type == VT::Double || r.type == VT::Double
                          || l.type == VT::Number || r.type == VT::Number;
        bool eitherFloat  = !eitherDouble && (l.type == VT::Float || r.type == VT::Float);
        if (eitherDouble) {
            double a = toDouble(l), b = toDouble(r);
            switch (op) {
                case ROp::Add: return Value::fromDouble(a + b);
                case ROp::Sub: return Value::fromDouble(a - b);
                case ROp::Mul: return Value::fromDouble(a * b);
                case ROp::Div: return Value::fromDouble(a / b);
                case ROp::Mod: return Value::fromDouble(fmod(a, b));
                default: break;
            }
        }
        if (eitherFloat) {
            float a = (float)toDouble(l), b = (float)toDouble(r);
            switch (op) {
                case ROp::Add: return Value::fromFloat(a + b);
                case ROp::Sub: return Value::fromFloat(a - b);
                case ROp::Mul: return Value::fromFloat(a * b);
                case ROp::Div: return Value::fromFloat(a / b);
                case ROp::Mod: return Value::fromFloat(fmodf(a, b));
                default: break;
            }
        }
        int64_t a = toInt(l), b = toInt(r);
        int64_t result = 0;
        switch (op) {
            case ROp::Add: result = a + b; break;
            case ROp::Sub: result = a - b; break;
            case ROp::Mul: result = a * b; break;
            case ROp::Div: if (b == 0) throw runtime_error("RegInterp: division by zero"); result = a / b; break;
            case ROp::Mod: if (b == 0) throw runtime_error("RegInterp: division by zero"); result = a % b; break;
            default: break;
        }
        bool wide = l.type == VT::Long || r.type == VT::Long
                 || l.type == VT::UInt64 || r.type == VT::UInt64;
        return wide ? Value::fromLong(result) : Value::fromInt((int32_t)result);
    }

    bool compare(ROp op, const Value& l, const Value& r) {
        if (l.type == VT::Int && r.type == VT::Int) {
            int32_t a = l.i4, b = r.i4;
            switch (op) {
                case ROp::CEq: return a == b; case ROp::CNe: return a != b;
                case ROp::CLt: return a < b;  case ROp::CLe: return a <= b;
                case ROp::CGt: return a > b;  case ROp::CGe: return a >= b;
                default: break;
            }
        }
        Value native;
        if (tryNativeOperator(op, l, r, native)) return toBool(native);
        if (l.type == VT::String || l.type == VT::CString
            || r.type == VT::String || r.type == VT::CString) {
            int c = toDisplayString(l).compare(toDisplayString(r));
            switch (op) {
                case ROp::CEq: return c == 0; case ROp::CNe: return c != 0;
                case ROp::CLt: return c < 0;  case ROp::CLe: return c <= 0;
                case ROp::CGt: return c > 0;  case ROp::CGe: return c >= 0;
                default: return false;
            }
        }
        bool lIsRef = l.type == VT::Struct || l.type == VT::Array || l.type == VT::Null;
        bool rIsRef = r.type == VT::Struct || r.type == VT::Array || r.type == VT::Null;
        if (lIsRef || rIsRef) {
            bool lNull = l.type == VT::Null || ((l.type == VT::Struct || l.type == VT::Array) && l.obj == nullptr);
            bool rNull = r.type == VT::Null || ((r.type == VT::Struct || r.type == VT::Array) && r.obj == nullptr);
            bool eq = (lNull || rNull) ? (lNull == rNull) : (l.obj == r.obj);
            switch (op) {
                case ROp::CEq: return eq;
                case ROp::CNe: return !eq;
                default: return false;
            }
        }
        double a = toDouble(l), b = toDouble(r);
        switch (op) {
            case ROp::CEq: return a == b; case ROp::CNe: return a != b;
            case ROp::CLt: return a < b;  case ROp::CLe: return a <= b;
            case ROp::CGt: return a > b;  case ROp::CGe: return a >= b;
            default: return false;
        }
    }

    Value exec(const RFuncBC& fn, RegView regs, CoroObj* co = nullptr, size_t startPc = 0) {
        size_t pc = startPc;
        JitFuncState* jsPtr = nullptr;
        while (pc < fn.code.size()) {
            const RInstr& ins = fn.code[pc];
            if (ins.line > 0 && !callStack_.empty()) callStack_.back().line = ins.line;
            try {
            switch (ins.op) {
                case ROp::Nop: case ROp::DebugBreak: break;

                case ROp::LdcInt:    regs[ins.rd] = Value::fromInt((int32_t)ins.immInt); break;
                case ROp::LdcIntS:   regs[ins.rd] = Value::fromInt((int32_t)ins.immInt); break;
                case ROp::LdcLong:   regs[ins.rd] = Value::fromLong(ins.immInt); break;
                case ROp::LdcFloat:  regs[ins.rd] = Value::fromFloat((float)ins.immFloat); break;
                case ROp::LdcDouble: regs[ins.rd] = Value::fromDouble(ins.immFloat); break;
                case ROp::LdcBool:   regs[ins.rd] = Value::fromBool(ins.immInt != 0); break;
                case ROp::LdcChar:   regs[ins.rd] = Value::fromChar((uint16_t)ins.immInt); break;
                case ROp::LdcByte:   regs[ins.rd] = Value::fromByte((int8_t)ins.immInt); break;
                case ROp::LdcShort:  regs[ins.rd] = Value::fromShort((int16_t)ins.immInt); break;
                case ROp::LdStr:     regs[ins.rd] = makeString(prog_.constPool.at(ins.cpIndex).strVal); break;
                case ROp::LdNull:    regs[ins.rd] = Value::null_v(); break;

                case ROp::Move: regs[ins.rd] = move(regs[ins.rs1]); regs[ins.rs1] = Value::null_v(); break;
                case ROp::Mov:  regs[ins.rd] = regs[ins.rs1]; break;

                case ROp::Add: case ROp::Sub: case ROp::Mul: case ROp::Div: case ROp::Mod: {
                    const Value& lv = regs[ins.rs1]; const Value& rv = regs[ins.rs2];
                    if (lv.type == VT::Int && rv.type == VT::Int) {
                        int32_t a = lv.i4, b = rv.i4;
                        switch (ins.op) {
                            case ROp::Add: regs[ins.rd] = Value::fromInt(a + b); break;
                            case ROp::Sub: regs[ins.rd] = Value::fromInt(a - b); break;
                            case ROp::Mul: regs[ins.rd] = Value::fromInt(a * b); break;
                            case ROp::Div:
                                if (b == 0) throw runtime_error("RegInterp: division by zero");
                                regs[ins.rd] = Value::fromInt(a / b); break;
                            case ROp::Mod:
                                if (b == 0) throw runtime_error("RegInterp: division by zero");
                                regs[ins.rd] = Value::fromInt(a % b); break;
                            default: break;
                        }
                    } else if (isPlainIntegral(lv.type) && isPlainIntegral(rv.type)) {
                        int64_t a = toInt(lv), b = toInt(rv);
                        int64_t result = 0;
                        switch (ins.op) {
                            case ROp::Add: result = a + b; break;
                            case ROp::Sub: result = a - b; break;
                            case ROp::Mul: result = a * b; break;
                            case ROp::Div:
                                if (b == 0) throw runtime_error("RegInterp: division by zero");
                                result = a / b; break;
                            case ROp::Mod:
                                if (b == 0) throw runtime_error("RegInterp: division by zero");
                                result = a % b; break;
                            default: break;
                        }
                        bool wide = lv.type == VT::Long || rv.type == VT::Long
                                 || lv.type == VT::UInt64 || rv.type == VT::UInt64;
                        regs[ins.rd] = wide ? Value::fromLong(result) : Value::fromInt((int32_t)result);
                    } else {
                        regs[ins.rd] = arith(ins.op, lv, rv);
                    }
                    break;
                }
                case ROp::Neg: {
                    Value v = regs[ins.rs1];
                    if (isFloaty(v)) regs[ins.rd] = Value::fromDouble(-toDouble(v));
                    else if (v.type == VT::Long || v.type == VT::UInt64) regs[ins.rd] = Value::fromLong(-toInt(v));
                    else regs[ins.rd] = Value::fromInt((int32_t)(-toInt(v)));
                    break;
                }
                case ROp::CEq: case ROp::CNe: case ROp::CLt: case ROp::CLe: case ROp::CGt: case ROp::CGe: {
                    const Value& lv = regs[ins.rs1]; const Value& rv = regs[ins.rs2];
                    bool result;
                    if (lv.type == VT::Int && rv.type == VT::Int) {
                        int32_t a = lv.i4, b = rv.i4;
                        switch (ins.op) {
                            case ROp::CEq: result = a == b; break;
                            case ROp::CNe: result = a != b; break;
                            case ROp::CLt: result = a < b;  break;
                            case ROp::CLe: result = a <= b; break;
                            case ROp::CGt: result = a > b;  break;
                            default:       result = a >= b; break;
                        }
                    } else if (isPlainIntegral(lv.type) && isPlainIntegral(rv.type)) {
                        double a = toDouble(lv), b = toDouble(rv);
                        switch (ins.op) {
                            case ROp::CEq: result = a == b; break;
                            case ROp::CNe: result = a != b; break;
                            case ROp::CLt: result = a < b;  break;
                            case ROp::CLe: result = a <= b; break;
                            case ROp::CGt: result = a > b;  break;
                            default:       result = a >= b; break;
                        }
                    } else {
                        result = compare(ins.op, lv, rv);
                    }
                    regs[ins.rd] = Value::fromBool(result);
                    break;
                }

                case ROp::And: regs[ins.rd] = Value::fromBool(toBool(regs[ins.rs1]) && toBool(regs[ins.rs2])); break;
                case ROp::Or:  regs[ins.rd] = Value::fromBool(toBool(regs[ins.rs1]) || toBool(regs[ins.rs2])); break;
                case ROp::BitAnd: {
                    const Value& lv = regs[ins.rs1]; const Value& rv = regs[ins.rs2];
                    int64_t res = toInt(lv) & toInt(rv);
                    regs[ins.rd] = (lv.type == VT::Long || rv.type == VT::Long || lv.type == VT::UInt64 || rv.type == VT::UInt64)
                        ? Value::fromLong(res) : Value::fromInt((int32_t)res);
                    break;
                }
                case ROp::BitOr: {
                    const Value& lv = regs[ins.rs1]; const Value& rv = regs[ins.rs2];
                    int64_t res = toInt(lv) | toInt(rv);
                    regs[ins.rd] = (lv.type == VT::Long || rv.type == VT::Long || lv.type == VT::UInt64 || rv.type == VT::UInt64)
                        ? Value::fromLong(res) : Value::fromInt((int32_t)res);
                    break;
                }
                case ROp::Xor: {
                    const Value& lv = regs[ins.rs1]; const Value& rv = regs[ins.rs2];
                    int64_t res = toInt(lv) ^ toInt(rv);
                    regs[ins.rd] = (lv.type == VT::Long || rv.type == VT::Long || lv.type == VT::UInt64 || rv.type == VT::UInt64)
                        ? Value::fromLong(res) : Value::fromInt((int32_t)res);
                    break;
                }
                case ROp::Not: regs[ins.rd] = Value::fromBool(!toBool(regs[ins.rs1])); break;

                case ROp::Shl: {
                    const Value& v = regs[ins.rs1];
                    int64_t res = toInt(v) << toInt(regs[ins.rs2]);
                    regs[ins.rd] = (v.type == VT::Long || v.type == VT::UInt64) ? Value::fromLong(res) : Value::fromInt((int32_t)res);
                    break;
                }
                case ROp::Shr: {
                    const Value& v = regs[ins.rs1];
                    int64_t res = toInt(v) >> toInt(regs[ins.rs2]);
                    regs[ins.rd] = (v.type == VT::Long || v.type == VT::UInt64) ? Value::fromLong(res) : Value::fromInt((int32_t)res);
                    break;
                }
                case ROp::UShr: {
                    const Value& v = regs[ins.rs1];
                    int64_t res = (int64_t)((uint64_t)toInt(v) >> toInt(regs[ins.rs2]));
                    regs[ins.rd] = (v.type == VT::Long || v.type == VT::UInt64) ? Value::fromLong(res) : Value::fromInt((int32_t)res);
                    break;
                }
                case ROp::BitNot: regs[ins.rd] = Value::fromInt(~toInt(regs[ins.rs1])); break;

                case ROp::Inc: {
                    const Value& v = regs[ins.rs1];
                    if (isFloaty(v)) regs[ins.rd] = Value::fromDouble(toDouble(v) + 1);
                    else if (v.type == VT::Long || v.type == VT::UInt64) regs[ins.rd] = Value::fromLong(toInt(v) + 1);
                    else regs[ins.rd] = Value::fromInt((int32_t)(toInt(v) + 1));
                    break;
                }
                case ROp::Dec: {
                    const Value& v = regs[ins.rs1];
                    if (isFloaty(v)) regs[ins.rd] = Value::fromDouble(toDouble(v) - 1);
                    else if (v.type == VT::Long || v.type == VT::UInt64) regs[ins.rd] = Value::fromLong(toInt(v) - 1);
                    else regs[ins.rd] = Value::fromInt((int32_t)(toInt(v) - 1));
                    break;
                }

                case ROp::Jmp:
                    if (jitEnabled_ && (size_t)ins.jumpTarget <= pc) {
                        if (!jsPtr) jsPtr = &jitStateFor(fn);
                        if (tryRunJitLoop(fn, *jsPtr, pc, ins, regs, pc)) continue;
                    }
                    pc = (size_t)ins.jumpTarget; continue;
                case ROp::BrTrue:  if (toBool(regs[ins.rs1]))  { pc = (size_t)ins.jumpTarget; continue; } break;
                case ROp::BrFalse: if (!toBool(regs[ins.rs1])) { pc = (size_t)ins.jumpTarget; continue; } break;

                case ROp::Cast: regs[ins.rd] = castTo(regs[ins.rs1], ins.label); break;

                case ROp::IsInst: {
                    const Value& v = regs[ins.rs1];
                    bool result = false;
                    if (v.type == VT::Struct && v.obj) {
                        auto* obj = static_cast<StructObj*>(v.obj);
                        result = isInstanceOf(obj->typeName, ins.label);
                        if (!result) {
                            string targetRef = mangleNamespaceClass("", ins.label);
                            string classRef = mangleNamespaceClass("", obj->typeName);
                            int guard = 0;
                            while (!classRef.empty() && guard++ < 256 && !result) {
                                auto cit = classByRef_.find(classRef);
                                if (cit != classByRef_.end())
                                    for (auto& ifc : cit->second->interfaceSlots)
                                        if (ifc.interfaceClassRef == targetRef) { result = true; break; }
                                classRef = parentOf(classRef);
                            }
                        }
                    }
                    regs[ins.rd] = Value::fromBool(result);
                    break;
                }

                case ROp::NewObj: {
                    const string& classRef = prog_.constPool.at(ins.cpIndex).strVal;
                    if (!ins.cachedClassInitDone) {
                        ensureClassInitialized(classRef);
                        ins.cachedClassInitDone = true;
                    }
                    if (!ins.cachedNewObjResolved) {
                        ins.cachedNewObjIsNative = nativeClasses_.count(classRef) != 0;
                        ins.cachedNewObjIsString = (classSimpleName(classRef) == "String");
                        auto cit = classByRef_.find(classRef);
                        ins.cachedNewObjClass = (cit != classByRef_.end()) ? cit->second : nullptr;
                        if (!ins.cachedNewObjIsNative) {
                            string ancestorRef = classRef;
                            int guard = 0;
                            while (!ancestorRef.empty() && guard++ < 256) {
                                if (classSimpleName(ancestorRef) == "Dictionary") { ins.cachedNewObjIsDict = true; break; }
                                ancestorRef = parentOf(ancestorRef);
                            }
                        }
                        ins.cachedNewObjResolved = true;
                    }
                    StructObj* obj = ins.cachedNewObjIsDict ? static_cast<StructObj*>(gc_.make<DictObj>()) : gc_.make<StructObj>();
                    obj->typeName = classSimpleName(classRef);
                    ClassTableEntry* cte = ins.cachedNewObjClass;
                    ClassTableEntry* fieldOwnerCte = cte;
                    if (!ins.cachedNewObjIsNative && !ins.cachedNewObjIsString) {
                        if (!ins.cachedNewObjFieldIndex && cte) {
                            string ownerRef = classRef;
                            ClassTableEntry* ownerCte = cte;
                            int guard = 0;
                            while (ownerCte && ownerCte->fields.empty() && guard++ < 256) {
                                string p = parentOf(ownerRef);
                                if (p.empty()) break;
                                auto pit = classByRef_.find(p);
                                if (pit == classByRef_.end()) break;
                                ownerRef = p;
                                ownerCte = pit->second;
                            }
                            ins.cachedNewObjFieldOwnerClass = ownerCte;
                            ins.cachedNewObjFieldIndex = getOrBuildFieldIndex(ownerRef, ownerCte);
                        }
                        fieldOwnerCte = ins.cachedNewObjFieldOwnerClass ? ins.cachedNewObjFieldOwnerClass : cte;
                        if (fieldOwnerCte) {
                            obj->fieldIndex = static_cast<const unordered_map<string, int>*>(ins.cachedNewObjFieldIndex);
                            obj->slots.reserve(fieldOwnerCte->fields.size());
                            obj->isValueType = cte && cte->isValueType;
                            bool pinned = false;
                            for (auto& f : fieldOwnerCte->fields) {
                                if (isStaticFieldEntry(f)) { obj->slots.push_back(Value::null_v()); continue; }
                                if (!pinned && f.typeDescriptor.size() > 1 && isValueTypeRef(f.typeDescriptor)) { gc_.addExternalRoot(obj); pinned = true; }
                                obj->slots.push_back(defaultForDescriptor(f.typeDescriptor));
                            }
                            if (pinned) gc_.removeExternalRoot(obj);
                        }
                    } else if (!ins.cachedNewObjIsNative) {
                        if (cte)
                            for (auto& f : cte->fields) {
                                if (isStaticFieldEntry(f)) continue;
                                obj->fields[f.name] = defaultForDescriptor(f.typeDescriptor);
                            }
                    }
                    Value v; v.type = VT::Struct; v.obj = obj;
                    regs[ins.rd] = v;
                    break;
                }
                case ROp::LdFld: {
                    auto& rv = regs[ins.rs1];
                    if (rv.type == VT::Array) {
                        string fname = fieldNameFromRef(prog_.constPool.at(ins.cpIndex).strVal);
                        if (fname == "Length") {
                            regs[ins.rd] = Value::fromInt((int64_t)asArray(rv)->items.size());
                        } else {
                            throw runtime_error("RegInterp: array has no field '" + fname + "'");
                        }
                        break;
                    }
                    auto* obj = asStruct(rv);
                    if (obj->fieldIndex && (const void*)obj->fieldIndex == ins.cachedFieldIndexMap) {
                        regs[ins.rd] = obj->slots[ins.cachedFieldSlot];
                        break;
                    }
                    string fname = fieldNameFromRef(prog_.constPool.at(ins.cpIndex).strVal);
                    if (obj->fieldIndex) {
                        auto sit = obj->fieldIndex->find(fname);
                        if (sit != obj->fieldIndex->end()) {
                            ins.cachedFieldIndexMap = obj->fieldIndex;
                            ins.cachedFieldSlot = (int32_t)sit->second;
                            regs[ins.rd] = obj->slots[sit->second];
                            break;
                        }
                    }
                    auto it = obj->fields.find(fname);
                    if (it != obj->fields.end()) { regs[ins.rd] = it->second; break; }
                    if (obj->hasNativePayload()) {
                        NativeHandler* getter = findNativeFieldAccessor(obj->typeName, fname, false);
                        if (getter) {
                            vector<Value> args{rv};
                            regs[ins.rd] = (*getter)(args);
                            break;
                        }
                    }
                    {   // not a field: a property read through a receiver whose static type was unknown (e.g. a captured variable)
                        string getter = resolveVirtual(obj->typeName, "get_" + fname, 0);
                        auto gfit = getter.empty() ? fnIndex_.end() : fnIndex_.find(getter);
                        if (gfit != fnIndex_.end()) { regs[ins.rd] = call(prog_.functions[gfit->second], vector<Value>{rv}); break; }
                    }
                    regs[ins.rd] = Value::null_v();
                    break;
                }
                case ROp::StFld: {
                    auto* obj = asStruct(regs[ins.rs1]);
                    if (obj->fieldIndex && (const void*)obj->fieldIndex == ins.cachedFieldIndexMap) {
                        obj->slots[ins.cachedFieldSlot] = regs[ins.rs2];
                        break;
                    }
                    string fname = fieldNameFromRef(prog_.constPool.at(ins.cpIndex).strVal);
                    if (obj->hasNativePayload()) {
                        NativeHandler* setter = findNativeFieldAccessor(obj->typeName, fname, true);
                        if (setter) {
                            vector<Value> args{regs[ins.rs1], regs[ins.rs2]};
                            (*setter)(args);
                            break;
                        }
                    }
                    if (obj->fieldIndex) {
                        auto sit = obj->fieldIndex->find(fname);
                        if (sit != obj->fieldIndex->end()) {
                            ins.cachedFieldIndexMap = obj->fieldIndex;
                            ins.cachedFieldSlot = (int32_t)sit->second;
                            obj->slots[sit->second] = regs[ins.rs2];
                            break;
                        }
                    }
                    {   // not a field: a property assignment through a receiver of unknown static type
                        string setter = resolveVirtual(obj->typeName, "set_" + fname, 1);
                        auto sfit = setter.empty() ? fnIndex_.end() : fnIndex_.find(setter);
                        if (sfit != fnIndex_.end()) { call(prog_.functions[sfit->second], vector<Value>{regs[ins.rs1], regs[ins.rs2]}); break; }
                    }
                    obj->fields[fname] = regs[ins.rs2];
                    break;
                }
                case ROp::LdSFld: {
                    string ref = prog_.constPool.at(ins.cpIndex).strVal;
                    ensureClassInitialized(classRefFromMethodRef(ref));
                    auto it = staticFields_.find(ref);
                    regs[ins.rd] = it != staticFields_.end() ? it->second : Value::fromInt(0);
                    break;
                }
                case ROp::StSFld: {
                    string ref = prog_.constPool.at(ins.cpIndex).strVal;
                    staticFields_[ref] = regs[ins.rs1];
                    ensureClassInitialized(classRefFromMethodRef(ref));
                    break;
                }

                case ROp::NewArr: {
                    int64_t len = toInt(regs[ins.rs1]);
                    string elemDesc = prog_.constPool.at(ins.cpIndex).strVal;
                    auto* arr = gc_.make<ArrayObj>();
                    gc_.checkAndTrackGrowth((size_t)len * sizeof(Value));
                    if (elemDesc.size() > 1 && isValueTypeRef(elemDesc)) {
                        // `new V[n]` of a struct type: every element is its OWN zero struct. (resize(n, one value) copied the
                        // same StructObj pointer into every slot, so writing arr[0].X changed all of them.)
                        gc_.addExternalRoot(arr);
                        arr->items.reserve((size_t)len);
                        for (int64_t k = 0; k < len; ++k) arr->items.push_back(newZeroStruct(elemDesc));
                        gc_.removeExternalRoot(arr);
                    } else {
                        arr->items.resize((size_t)len, defaultForDescriptor(elemDesc));
                    }
                    Value v; v.type = VT::Array; v.obj = arr;
                    regs[ins.rd] = v;
                    break;
                }
                case ROp::LdElem: {
                    if (regs[ins.rs1].type == VT::String || regs[ins.rs1].type == VT::CString) {
                        const string& s = unboxStr(regs[ins.rs1]);
                        int64_t idx = toInt(regs[ins.rs2]);
                        if (idx < 0 || (size_t)idx >= s.size())
                            throw runtime_error("String index out of bounds: " + to_string(idx));
                        regs[ins.rd] = Value::fromChar((uint16_t)(unsigned char)s[(size_t)idx]);
                        break;
                    }
                    auto* arr = asArray(regs[ins.rs1]);
                    regs[ins.rd] = arr->at(toInt(regs[ins.rs2]));
                    break;
                }
                case ROp::StElem: {
                    auto* arr = asArray(regs[ins.rd]);
                    arr->at(toInt(regs[ins.rs1])) = regs[ins.rs2];
                    break;
                }
                case ROp::LdLen: {
                    if (regs[ins.rs1].type == VT::String || regs[ins.rs1].type == VT::CString) {
                        regs[ins.rd] = Value::fromInt((int64_t)unboxStr(regs[ins.rs1]).size());
                        break;
                    }
                    auto* arr = asArray(regs[ins.rs1]);
                    regs[ins.rd] = Value::fromInt((int64_t)arr->items.size());
                    break;
                }

                case ROp::CallStatic: {
                    if (ins.cachedFnIdx >= 0) {
                        lastResult_ = call(prog_.functions[ins.cachedFnIdx], ins, regs);
                        break;
                    }
                    if (ins.cachedNative) {
                        NativeArgsScope scope(this);
                        scope.args.reserve(ins.callArgs.size());
                        for (uint16_t reg : ins.callArgs) scope.args.push_back(regs[reg]);
                        lastResult_ = (*static_cast<const NativeHandler*>(ins.cachedNative))(scope.args);
                        break;
                    }
                    string methodRef = prog_.constPool.at(ins.cpIndex).strVal;
                    ensureClassInitialized(classRefFromMethodRef(methodRef));
                    auto fit = fnIndex_.find(methodRef);
                    if (fit != fnIndex_.end()) {
                        ins.cachedFnIdx = (int32_t)fit->second;
                        lastResult_ = call(prog_.functions[fit->second], ins, regs);
                        break;
                    }
                    vector<Value> args;
                    args.reserve(ins.callArgs.size());
                    for (uint16_t reg : ins.callArgs) args.push_back(regs[reg]);
                    {
                        string classRef = classRefFromMethodRef(methodRef);
                        string member   = methodNameFromRef(methodRef);
                        auto nit = nativeMethods_.find(classRef + "::" + member);
                        if (nit != nativeMethods_.end()) {
                            ins.cachedNative = static_cast<const void*>(&nit->second);
                            lastResult_ = nit->second(args);
                            break;
                        }
                    }
                    lastResult_ = invokeExactOrBuiltin(methodRef, args);
                    break;
                }

                case ROp::CallDirect: {
                    if (ins.callArgs.empty())
                        throw runtime_error("RegInterp: CallDirect requires a receiver (arg0), got none: "
                                            + prog_.constPool.at(ins.cpIndex).strVal);
                    if (ins.cachedFnIdx >= 0) {
                        lastResult_ = call(prog_.functions[ins.cachedFnIdx], ins, regs);
                        break;
                    }
                    string methodRef = prog_.constPool.at(ins.cpIndex).strVal;
                    string classRef = classRefFromMethodRef(methodRef);
                    bool isNativeCtor = methodNameFromRef(methodRef) == ".ctor" && nativeClasses_.count(classRef);
                    if (!isNativeCtor) {
                        auto fit = fnIndex_.find(methodRef);
                        if (fit != fnIndex_.end()) {
                            ins.cachedFnIdx = (int32_t)fit->second;
                            lastResult_ = call(prog_.functions[fit->second], ins, regs);
                            break;
                        }
                    }
                    vector<Value> args;
                    args.reserve(ins.callArgs.size());
                    for (uint16_t reg : ins.callArgs) args.push_back(regs[reg]);
                    if (isNativeCtor) {
                        int arity = (int)args.size() - 1;
                        auto it = nativeCtors_.find(classRef + "#" + to_string(arity));
                        if (it == nativeCtors_.end())
                            throw runtime_error("RegInterp: no native constructor of '" + classRef
                                                + "' registered for " + to_string(arity) + " argument(s)");
                        lastResult_ = it->second(args);
                        break;
                    }
                    lastResult_ = invokeExactOrBuiltin(methodRef, args);
                    break;
                }

                case ROp::CallVirtual: {
                    if (ins.callArgs.empty())
                        throw runtime_error("RegInterp: CallVirtual requires a receiver (arg0), got none: "
                                            + prog_.constPool.at(ins.cpIndex).strVal);
                    const Value& receiver0 = regs[ins.callArgs[0]];
                    if (receiver0.type == VT::Struct && receiver0.obj) {
                        auto* obj0 = static_cast<StructObj*>(receiver0.obj);
                        if (ins.cachedVirtualType == obj0->typeName) {
                            if (ins.cachedVirtualFnIdx >= 0) {
                                lastResult_ = call(prog_.functions[ins.cachedVirtualFnIdx], ins, regs);
                                break;
                            }
                            if (ins.cachedNative) {
                                NativeArgsScope scope(this);
                                scope.args.reserve(ins.callArgs.size());
                                for (uint16_t reg : ins.callArgs) scope.args.push_back(regs[reg]);
                                lastResult_ = (*static_cast<const NativeHandler*>(ins.cachedNative))(scope.args);
                                break;
                            }
                        }
                    }
                    string methodRef = prog_.constPool.at(ins.cpIndex).strVal;
                    string mname = methodNameFromRef(methodRef);
                    Value builtinResult;
                    int argCount = (int)ins.callArgs.size() - 1;
                    if (receiver0.type != VT::Struct) {
                        vector<Value> methodArgs;
                        methodArgs.reserve(argCount > 0 ? (size_t)argCount : 0);
                        for (size_t i = 1; i < ins.callArgs.size(); ++i) methodArgs.push_back(regs[ins.callArgs[i]]);
                        if (tryBuiltinInstanceMethod(receiver0, mname, methodArgs, builtinResult)) {
                            lastResult_ = builtinResult;
                            break;
                        }
                    }
                    auto* obj = asStruct(receiver0);
                    string resolvedRef = resolveVirtual(obj->typeName, mname, argCount);
                    if (!resolvedRef.empty()) {
                        auto fit = fnIndex_.find(resolvedRef);
                        if (fit != fnIndex_.end()) {
                            ins.cachedVirtualType   = obj->typeName;
                            ins.cachedVirtualFnIdx  = (int32_t)fit->second;
                            lastResult_ = call(prog_.functions[fit->second], ins, regs);
                            break;
                        }
                        vector<Value> args;
                        args.reserve(ins.callArgs.size());
                        for (uint16_t reg : ins.callArgs) args.push_back(regs[reg]);
                        {
                            string classRef2 = classRefFromMethodRef(resolvedRef);
                            string member2 = methodNameFromRef(resolvedRef);
                            auto nit2 = nativeMethods_.find(classRef2 + "::" + member2);
                            if (nit2 != nativeMethods_.end()) {
                                ins.cachedVirtualType = obj->typeName;
                                ins.cachedNative = static_cast<const void*>(&nit2->second);
                                lastResult_ = nit2->second(args);
                                break;
                            }
                        }
                        lastResult_ = invokeExactOrBuiltin(resolvedRef, args); break;
                    }
                    if (obj->hasNativePayload()) {
                        string classRef = mangleNamespaceClass("", obj->typeName);
                        auto it = nativeMethods_.find(classRef + "::" + mname);
                        if (it != nativeMethods_.end()) {
                            vector<Value> args;
                            args.reserve(ins.callArgs.size());
                            for (uint16_t reg : ins.callArgs) args.push_back(regs[reg]);
                            lastResult_ = it->second(args); break;
                        }
                    }
                    throw runtime_error("RegInterp: no override of '" + mname
                                        + "' found in class chain starting at '" + obj->typeName + "'");
                }

                case ROp::CallInterface: {
                    if (ins.callArgs.empty())
                        throw runtime_error("RegInterp: CallInterface requires a receiver (arg0), got none: "
                                            + prog_.constPool.at(ins.cpIndex).strVal);
                    const Value& receiver0 = regs[ins.callArgs[0]];
                    if (receiver0.type == VT::Struct && receiver0.obj) {
                        auto* obj0 = static_cast<StructObj*>(receiver0.obj);
                        if (ins.cachedVirtualFnIdx >= 0 && ins.cachedVirtualType == obj0->typeName) {
                            lastResult_ = call(prog_.functions[ins.cachedVirtualFnIdx], ins, regs);
                            break;
                        }
                    }
                    string methodRef = prog_.constPool.at(ins.cpIndex).strVal;
                    auto* obj = asStruct(receiver0);
                    string ifaceRef = classRefFromMethodRef(methodRef);
                    string mname = methodNameFromRef(methodRef);
                    string resolvedRef = resolveInterfaceSlot(obj->typeName, ifaceRef, mname);
                    if (resolvedRef.empty())
                        throw runtime_error("RegInterp: class '" + obj->typeName
                                            + "' has no interface-slot implementation of '" + mname + "'");
                    auto fit = fnIndex_.find(resolvedRef);
                    if (fit != fnIndex_.end()) {
                        ins.cachedVirtualType  = obj->typeName;
                        ins.cachedVirtualFnIdx = (int32_t)fit->second;
                        lastResult_ = call(prog_.functions[fit->second], ins, regs);
                        break;
                    }
                    vector<Value> args;
                    args.reserve(ins.callArgs.size());
                    for (uint16_t reg : ins.callArgs) args.push_back(regs[reg]);
                    lastResult_ = invokeExactOrBuiltin(resolvedRef, args);
                    break;
                }

                case ROp::CallCallable: {
                    if (ins.callArgs.empty())
                        throw runtime_error("RegInterp: CallCallable requires a closure value, got none");
                    vector<Value> args;
                    for (size_t i = 1; i < ins.callArgs.size(); ++i) args.push_back(regs[ins.callArgs[i]]);
                    lastResult_ = invokeCallable(regs[ins.callArgs[0]], move(args));
                    break;
                }

                case ROp::TryBegin: case ROp::TryEnd: break;

                case ROp::MovException: regs[ins.rd] = pendingException_; break;

                case ROp::Throw: {
                    Value excVal = regs[ins.rs1];
                    string typeName = (excVal.type == VT::Struct && excVal.obj)
                        ? static_cast<StructObj*>(excVal.obj)->typeName : "Exception";
                    string msg = "uncaught exception";
                    if (excVal.type == VT::Struct && excVal.obj) {
                        auto* o = static_cast<StructObj*>(excVal.obj);
                        auto mit = o->fields.find("Message");
                        if (mit != o->fields.end()) msg = typeName + ": " + toDisplayString(mit->second);
                    }
                    throw GSException(excVal, msg, captureTrace());
                }

                case ROp::Rethrow: {
                    string typeName = (pendingException_.type == VT::Struct && pendingException_.obj)
                        ? static_cast<StructObj*>(pendingException_.obj)->typeName : "Exception";
                    throw GSException(pendingException_, "rethrown " + typeName, captureTrace());
                }

                case ROp::In: {
                    const Value& needle = regs[ins.rs1];
                    const Value& haystack = regs[ins.rs2];
                    if (haystack.type == VT::String || haystack.type == VT::CString) {
                        const string& hay = unboxStr(haystack);
                        string ndl;
                        switch (needle.type) {
                            case VT::Char: case VT::Byte: case VT::Short: case VT::Int:
                            case VT::Long: case VT::UInt: case VT::UInt64: case VT::Bool: case VT::Boolean:
                                ndl = string(1, (char)toInt(needle));
                                break;
                            default:
                                ndl = toDisplayString(needle);
                        }
                        regs[ins.rd] = Value::fromBool(hay.find(ndl) != string::npos);
                        break;
                    }
                    if (haystack.type == VT::Array && haystack.obj) {
                        auto* arr = static_cast<ArrayObj*>(haystack.obj);
                        bool found = false;
                        for (auto& item : arr->items) {
                            if (compare(ROp::CEq, item, needle)) { found = true; break; }
                        }
                        regs[ins.rd] = Value::fromBool(found);
                        break;
                    }
                    throw runtime_error("RegInterp: 'in' requires a String or Array on the right-hand side");
                }

                case ROp::AddImm: case ROp::SubImm: case ROp::MulImm: {
                    const Value& lv = regs[ins.rs1];
                    int32_t imm = (int32_t)ins.immInt;
                    if (lv.type == VT::Int) {
                        int32_t a = lv.i4;
                        switch (ins.op) {
                            case ROp::AddImm: regs[ins.rd] = Value::fromInt(a + imm); break;
                            case ROp::SubImm: regs[ins.rd] = Value::fromInt(a - imm); break;
                            case ROp::MulImm: regs[ins.rd] = Value::fromInt(a * imm); break;
                            default: break;
                        }
                    } else if (isPlainIntegral(lv.type)) {
                        int64_t a = toInt(lv), b = (int64_t)imm, result = 0;
                        switch (ins.op) {
                            case ROp::AddImm: result = a + b; break;
                            case ROp::SubImm: result = a - b; break;
                            case ROp::MulImm: result = a * b; break;
                            default: break;
                        }
                        bool wide = lv.type == VT::Long || lv.type == VT::UInt64;
                        regs[ins.rd] = wide ? Value::fromLong(result) : Value::fromInt((int32_t)result);
                    } else {
                        ROp baseOp = ins.op == ROp::AddImm ? ROp::Add : ins.op == ROp::SubImm ? ROp::Sub : ROp::Mul;
                        regs[ins.rd] = arith(baseOp, lv, Value::fromInt(imm));
                    }
                    break;
                }

                case ROp::MovResult: regs[ins.rd] = lastResult_; break;

                case ROp::Ret:    return Value::null_v();
                case ROp::RetVal: return regs[ins.rs1];

                case ROp::Await: {
                    if (!co) throw runtime_error("RegInterp: 'await' executed outside an async frame");
                    const Value taskV = regs[ins.rs1];
                    if (taskV.type != VT::Struct || !taskV.obj)
                        throw GSException(makeBuiltinException("NullReferenceException", "await on a null Task"), "NullReferenceException: await on a null Task", captureTrace());
                    Value stV, resV, errV;
                    if (!fieldByName(taskV, "state", stV)) throw runtime_error("RegInterp: await expects a Task (import threading;)");
                    int64_t st = toInt(stV);
                    if (st == 0) {                              // pending: suspend; this instruction runs again on resume
                        co->pc = pc; co->suspended = true;
                        registerResume(co, taskV);
                        return Value::null_v();
                    }
                    if (st == 1) { fieldByName(taskV, "result", resV); regs[ins.rd] = resV; break; }
                    fieldByName(taskV, "error", errV);
                    string tn = (errV.type == VT::Struct && errV.obj) ? static_cast<StructObj*>(errV.obj)->typeName : "Exception";
                    throw GSException(errV, tn + " (from awaited task)", captureTrace());
                }
                case ROp::LockEnter: lockEnter(regs[ins.rs1]); break;
                case ROp::LockExit:  lockExit(regs[ins.rs1]);  break;
                case ROp::Yield: {
                    if (!co || !co->isGen) throw runtime_error("RegInterp: 'yield' executed outside an iterator frame");
                    co->current = regs[ins.rs1]; co->pc = pc + 1; co->suspended = true;
                    return Value::null_v();
                }

                default:
                    throw runtime_error("RegInterp: opcode not yet implemented in Phase 3: "
                                         + to_string((int)ins.op));
            }
            } catch (GSException& gsEx) {
                string typeName = (gsEx.value.type == VT::Struct && gsEx.value.obj)
                    ? static_cast<StructObj*>(gsEx.value.obj)->typeName : "Exception";
                int handlerPC = findHandlerPC(fn, pc, typeName);
                if (handlerPC >= 0) { pendingException_ = gsEx.value; pc = (size_t)handlerPC; continue; }
                throw;
            } catch (const std::exception& stdEx) {
                Value excVal = makeBuiltinException(inferExcTypeFromMessage(stdEx.what()), stdEx.what());
                string typeName = static_cast<StructObj*>(excVal.obj)->typeName;
                int handlerPC = findHandlerPC(fn, pc, typeName);
                if (handlerPC >= 0) { pendingException_ = excVal; pc = (size_t)handlerPC; continue; }
                throw GSException(excVal, stdEx.what(), captureTrace());
            }
            ++pc;
        }
        return Value::null_v();
    }

    Value lastResult_;
    Value pendingException_;

    Value castTo(const Value& v, const string& targetDesc) {
        if (targetDesc.empty() || targetDesc == "?" || targetDesc == "T") return v;
        if (v.type == VT::Struct && v.obj) {
            auto* obj = static_cast<StructObj*>(v.obj);
            string targetName = classSimpleName(targetDesc);
            if (!isInstanceOf(obj->typeName, targetName))
                throw runtime_error("RegInterp: invalid cast — '" + obj->typeName
                                    + "' is not a '" + targetName + "' (and no conversion exists)");
            return v;
        }
        if (targetDesc.size() == 1) {
            switch (targetDesc[0]) {
                case 'I': return Value::fromInt((int32_t)toInt(v));
                case 'J': case 'L': return Value::fromLong(toInt(v));
                case 'F': return Value::fromFloat((float)toDouble(v));
                case 'D': return Value::fromDouble(toDouble(v));
                case 'Z': return Value::fromBool(toBool(v));
                case 'C': return Value::fromChar((uint16_t)toInt(v));
                case 'B': return Value::fromByte((int8_t)toInt(v));
                case 'S': return Value::fromShort((int16_t)toInt(v));
                case 'U': return Value::fromUInt((uint32_t)toInt(v));
                case 'W': return Value::fromUInt64((uint64_t)toInt(v));
                default: break;
            }
        }
        return v;
    }

    StructObj* asStruct(const Value& v) {
        if (v.type == VT::Null)
            throw runtime_error("RegInterp: null reference — cannot access a field or method on a null value");
        if (v.type != VT::Struct)
            throw runtime_error("RegInterp: field/method access on a non-object value (internal type mismatch)");
        if (!v.obj)
            throw runtime_error("RegInterp: null reference — cannot access a field or method on a null value");
        return static_cast<StructObj*>(v.obj);
    }
    ArrayObj* asArray(const Value& v) {
        if (v.type == VT::Null)
            throw runtime_error("RegInterp: null reference — cannot index or access length on a null array");
        if (v.type != VT::Array)
            throw runtime_error("RegInterp: index/length access on a non-array value (internal type mismatch)");
        if (!v.obj)
            throw runtime_error("RegInterp: null reference — cannot index or access length on a null array");
        return static_cast<ArrayObj*>(v.obj);
    }

    string parentOf(const string& classRef) {
        auto cit = classByRef_.find(classRef);
        if (cit != classByRef_.end() && !cit->second->parent.empty()) return cit->second->parent;
        auto nit = nativeBaseClasses_.find(classRef);
        if (nit != nativeBaseClasses_.end()) return nit->second;
        return "";
    }

    NativeHandler* findNativeFieldAccessor(const string& runtimeTypeName, const string& fieldName, bool wantSetter) {
        string classRef = mangleNamespaceClass("", runtimeTypeName);
        auto& table = wantSetter ? nativeFieldSetters_ : nativeFieldGetters_;
        int guard = 0;
        while (!classRef.empty() && guard++ < 256) {
            auto it = table.find(classRef + "::" + fieldName);
            if (it != table.end()) return &it->second;
            classRef = parentOf(classRef);
        }
        return nullptr;
    }

    unordered_map<string, string> virtualResolveCache_;

    string resolveVirtual(const string& runtimeTypeName, const string& methodName, int argCount = -1) {
        string cacheKey = runtimeTypeName;
        cacheKey += '\x1f';
        cacheKey += methodName;
        cacheKey += '\x1f';
        cacheKey += to_string(argCount);
        auto cacheIt = virtualResolveCache_.find(cacheKey);
        if (cacheIt != virtualResolveCache_.end()) return cacheIt->second;

        string classRef = mangleNamespaceClass("", runtimeTypeName);
        string result, firstNameMatch;
        int guard = 0;
        while (!classRef.empty() && guard++ < 256) {
            auto cit = classByRef_.find(classRef);
            if (cit != classByRef_.end()) {
                bool found = false;
                for (auto& mref : cit->second->virtualMethods) {
                    if (methodNameFromRef(mref) != methodName) continue;
                    if (firstNameMatch.empty()) firstNameMatch = mref;
                    if (argCount < 0 || argCountFromMethodRef(mref) - 1 == argCount) { result = mref; found = true; break; }
                }
                if (found) break;
            }
            if (nativeClasses_.count(classRef) && nativeMethods_.count(classRef + "::" + methodName)) {
                result = classRef + "::" + methodName + "()";
                break;
            }
            classRef = parentOf(classRef);
        }
        if (result.empty()) result = firstNameMatch;
        virtualResolveCache_[move(cacheKey)] = result;
        return result;
    }

    bool isInstanceOf(const string& runtimeTypeName, const string& targetTypeName) {
        if (runtimeTypeName == targetTypeName) return true;
        string classRef = mangleNamespaceClass("", runtimeTypeName);
        string targetRef = mangleNamespaceClass("", targetTypeName);
        int guard = 0;
        while (!classRef.empty() && guard++ < 256) {
            if (classRef == targetRef) return true;
            classRef = parentOf(classRef);
        }
        return false;
    }

    int findHandlerPC(const RFuncBC& fn, size_t pc, const string& excTypeName) {
        for (auto& e : fn.exceptionTable) {
            if (pc < e.startPC || pc >= e.endPC) continue;
            if (e.catchType.empty() || isInstanceOf(excTypeName, e.catchType)) return (int)e.handlerPC;
        }
        return -1;
    }

    static string inferExcTypeFromMessage(const string& msg) {
        if (msg.find("OutOfMemoryError") != string::npos)
            return "OutOfMemoryError";
        if (msg.find("StackOverflowError") != string::npos)
            return "StackOverflowError";
        if (msg.find("division by zero") != string::npos || msg.find("Division by zero") != string::npos)
            return "DivisionByZeroException";
        if (msg.find("empty array") != string::npos)
            return "ArithmeticException";
        if (msg.find("index out of bounds") != string::npos || msg.find("Index out of bounds") != string::npos)
            return "IndexOutOfBoundsException";
        if (msg.find("null") != string::npos || msg.find("Null") != string::npos)
            return "NullReferenceException";
        return "Exception";
    }

    // A GScript string is now a normal Value (VT::String, backed by
    // Value::aux->str) — NOT a boxed "String" struct object. The old
    // boxed form allocated a StructObj + an ArrayObj + two Value
    // entries (48 bytes) PER CHARACTER to emulate a java.lang.String's
    // UTF-16 byte[]+coder layout — real, measured cost for something
    // as basic as a string literal. Every caller below (LdStr,
    // substring/toUpper/toLower/split/toString/exception messages, ...)
    // gets the fix for free since they all go through this one
    // function; none of their call sites needed to change.
    Value makeString(const string& raw) { return Value::fromStr(raw); }

    // Called from a constructor for every `[Export]` field:
    // args = {this, className, fieldName, typeName}.
    static bool structSlot(StructObj* obj, const string& name, Value*& slot) {
        if (obj->fieldIndex) {
            auto it = obj->fieldIndex->find(name);
            if (it != obj->fieldIndex->end() && (size_t)it->second < obj->slots.size()) {
                slot = &obj->slots[it->second];
                return true;
            }
        }
        auto fit = obj->fields.find(name);
        if (fit != obj->fields.end()) { slot = &fit->second; return true; }
        return false;
    }
    static Value coerceExportValue(const Value& v, const string& t) {
        bool numeric = v.type == VT::Int || v.type == VT::Long || v.type == VT::Float
                    || v.type == VT::Double || v.type == VT::Bool || v.type == VT::Boolean;
        if (!numeric) return v;
        if (t == "float" || t == "float32" || t == "f32") return Value::fromFloat((float)v.toNumber());
        if (t == "double" || t == "float64" || t == "f64") return Value::fromDouble(v.toNumber());
        if (t == "long" || t == "int64" || t == "i64")    return Value::fromLong((int64_t)v.toNumber());
        if (t == "int" || t == "int32" || t == "i32" || t == "short" || t == "int16" || t == "byte"
            || t == "int8" || t == "uint8" || t == "uint16" || t == "uint32" || t == "uint")
            return Value::fromInt((int64_t)v.toNumber());
        if (t == "bool" || t == "boolean") return Value::fromBool(v.toNumber() != 0);
        return v;
    }
    void applyExportedField(const vector<Value>& args) {
        if (args[0].type != VT::Struct || !args[0].obj) return;
        auto* obj = static_cast<StructObj*>(args[0].obj);
        ExportRequest req;
        req.className = toDisplayString(args[1]);
        req.fieldName = toDisplayString(args[2]);
        req.typeName  = toDisplayString(args[3]);
        if (args.size() >= 5) req.key = toDisplayString(args[4]);
        req.self      = args[0];
        Value* slot = nullptr;
        bool haveSlot = structSlot(obj, req.fieldName, slot);
        req.current = haveSlot ? *slot : Value::null_v();
        Value out;
        bool provided = false;
        auto it = exportFields_.find(req.className + "::" + req.fieldName);
        if (it != exportFields_.end()) provided = it->second(req, out);
        else if (exportProvider_)      provided = exportProvider_(req, out);
        if (!provided) return;                       // native declined: keep the script's value
        out = coerceExportValue(out, req.typeName);
        if (haveSlot) *slot = out;
        else          obj->fields[req.fieldName] = out;
    }

    // A GScript string is always a normal Value now (VT::String/CString,
    // backed by Value::aux->str) — there is no boxed "String" struct
    // representation left to unwrap (see makeString above), so this is
    // now just a named accessor kept for readability at call sites,
    // not a real unwrap.
    static string unboxStr(const Value& v) { return v.auxStr(); }

    Value makeBuiltinException(const string& typeName, const string& message) {
        auto* obj = gc_.make<StructObj>();
        obj->typeName = typeName;
        obj->fields["Message"] = makeString(message);
        Value v; v.type = VT::Struct; v.obj = obj;
        return v;
    }

    string resolveInterfaceSlot(const string& runtimeTypeName, const string& interfaceRef, const string& methodName) {
        string classRef = mangleNamespaceClass("", runtimeTypeName);
        auto cit = classByRef_.find(classRef);
        if (cit == classByRef_.end()) return "";
        for (auto& ifc : cit->second->interfaceSlots) {
            if (ifc.interfaceClassRef != interfaceRef) continue;
            for (auto& slot : ifc.methodSlots)
                if (slot.first == methodName) return slot.second;
        }
        return "";
    }

    Value invokeExactOrBuiltin(const string& resolvedMethodRef, vector<Value>& args) {
        auto it = fnIndex_.find(resolvedMethodRef);
        if (it != fnIndex_.end()) return call(prog_.functions[it->second], args);
        string classRef = classRefFromMethodRef(resolvedMethodRef);
        string member   = methodNameFromRef(resolvedMethodRef);
        auto nit = nativeMethods_.find(classRef + "::" + member);
        if (nit != nativeMethods_.end()) return nit->second(args);
        Value out;
        if (tryBuiltinCall(classRef, member, args, out)) return out;
        throw runtime_error("RegInterp: unresolved call target '" + resolvedMethodRef + "'");
    }

#include "gs_vm_threads.inc"
};

