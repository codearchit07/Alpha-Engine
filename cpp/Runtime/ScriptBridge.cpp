// =============================================================================
// Runtime/ScriptBridge.cpp — GScript VM embedding.
// THE FILE THAT OWNS THE VM (Runtime/Binding.cpp also uses the VM's own Class:: binding API).
// =============================================================================
// Verified against the real VM sources in cpp/vm/ (see tools/script_host_test/,
// which builds and runs THIS file on a desktop against a mock engine).
//
// VM SURFACE USED (everything a VM upgrade could break is on this list; the
// same list is in docs/VM_UPGRADE.md):
//   Lexer / Parser::parseProgram / SemanticAnalyser::run / SemanticError::diags
//   RegIRGen::compile / setOptLevel            -> RProgBC (.functions .classTable)
//   RegInterp(RProgBC)  ::callByName  ::pluginNewObject  ::gc()
//   RegInterp::registerNativeClass / registerNativeMethod
//   RegInterp::setJitEnabled, splitArgDescriptorsPublic
//   GC::addExternalRoot / removeExternalRoot / collect
//   Class::bindStruct/bindConstructor/bindField/bindOperator/bindMethod/
//         bindConstant/applyTo, wrapNativeRef<T>, unwrapNative<T>, GSMarshal<T>
//   Function-name mangling:  "C<Class>;::<method>(<argDescs>)<ret>",
//         instance methods carry the receiver as the first descriptor.
// If a new VM changes any of that, fix it HERE; nothing else in the engine knows.
// =============================================================================
#include <thread>
#include <sys/stat.h>
#include "world/Collider.h"   // TDWorld::CollisionInfo (handed to OnCollision* / OnTrigger*)
#include "ScriptBridge.h"
#include "ScriptAPI.h"
#include "io/FileSystem.h"   // assets:// for the VM's module lookups
#include "Binding.h"             // BindNativeClasses(): every native class the VM exposes
#include "Vector3Bindings.h"      // SVec3
#include "nodes/Nodes.h"          // Node3D and the structs that extend it
#include "foundation/NodeObject.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#define TAG "ScriptBridge"
#include "foundation/Log.h"
#include "engine/CrashLog.h"

// ── The only gs_*.h includes in the whole engine ────────────────────────────
#include "../vm/gs_regbindings.h"
#include "StructCodec.h"     // Vector3 is a G# struct
#include "../vm/gs_regirgen.h"
#include "../vm/gs_sema.h"
#include "../vm/gs_lexer.h"
#include "../vm/gs_parser.h"

using std::string;
using std::vector;
using std::unique_ptr;
using std::unordered_map;

namespace {

// ── VM-side types (adapters; the engine never sees these) ───────────────────
std::recursive_mutex& bridgeMutex() { static std::recursive_mutex m; return m; }   // the VM is single-threaded
#define BRIDGE_LOCK std::lock_guard<std::recursive_mutex> _bridgeLock(bridgeMutex())

ScriptBridge::SourceReader gReader = nullptr;
bool   gInitDone = false;
string gLastError;

// ── Lifecycle / contact events a script class may implement ─────────────────
enum Ev { EvAwake, EvStart, EvUpdate, EvFixed, EvLate, EvDestroy, EvMove,
          EvColEnter, EvColStay, EvColExit, EvTrigEnter, EvTrigStay, EvTrigExit, EvCount };
// Unity-style capitalization, matching NodeScript.h (the native-script base class)
// name for name so GScript and C++ scripts follow one convention in this engine.
const char* const kEvName[EvCount] = {
    "Awake", "Start", "Update", "FixedUpdate", "LateUpdate", "OnDestroy", "OnMove",
    "OnCollisionEnter", "OnCollisionStay", "OnCollisionExit",
    "OnTriggerEnter", "OnTriggerStay", "OnTriggerExit" };
bool evTakesDt(int e)      { return e == EvUpdate || e == EvFixed || e == EvLate; }
bool evTakesOther(int e)   { return e >= EvColEnter; }

struct MethodRef { string mangled; int argc = -1; /* excluding receiver; -1 = absent */ };

struct ClassInfo {
    string name;                       // "PlayerMover"
    string ref;                        // "CPlayerMover;"
    MethodRef assetPackets;            // static __AssetPackets() synthesized from [AssetPackets("dir/")] (DataObject classes)
    MethodRef ev[EvCount];             // lifecycle, resolved through the inheritance chain
    unordered_map<string, MethodRef> methods;   // every instance method by name (SendMessage/HasMethod)
};

struct Program {
    unique_ptr<RegInterp> vm;
    MethodRef pump;                             // static EngineLoop.Frame(float): Native.Pump() + Coroutines.Tick(dt)
    unordered_map<string, ClassInfo> classes;   // key = class name (== file base name)
    unordered_map<string, string> parentOf;     // classRef -> parent classRef (for GetComponent<Base>())
};

struct Slot {
    Program*   prog = nullptr;
    ClassInfo* ci   = nullptr;
    Value      inst;
    bool       occupied = false;
    uint32_t   generation = 0;
    uint32_t   errCount = 0;
};
// deque: references stay valid when a script instantiates another script mid-call.
std::deque<Slot>& slots() { static std::deque<Slot> v; return v; }
unique_ptr<Program>& mainProg() { static unique_ptr<Program> p; return p; }

// ── assets:// for the VM ────────────────────────────────────────────────────
// The VM finds a module (`import threading;`) by opening files under its module directory. In the APK those are assets, so the
// directory is the virtual path assets://modules and gsvfs (vm/gs_vfs.h) is told how to read it.
const char* kModuleDir   = "assets://modules";    // assets/modules/<package>/*.gs + *.gsrc
const char* kProjectRoot = "assets://project";    // (nothing lives here: every package of the game is a section of the one compiled unit)

std::string assetPathOf(const std::string& virt) {            // "assets://modules/lang/List.gsrc" -> "modules/lang/List.gsrc"
    size_t i = virt.find("://");
    std::string p = i == std::string::npos ? virt : virt.substr(i + 3);
    while (!p.empty() && p.back() == '/') p.pop_back();
    return p;
}
void installVmFiles() {
    static bool done = false;
    if (done) return;
    done = true;
    gsvfs::hooks().read   = [](const std::string& p, std::string& out) { return FileSystem::assetRead(assetPathOf(p).c_str(), out); };
    gsvfs::hooks().exists = [](const std::string& p) { return FileSystem::assetExists(assetPathOf(p).c_str()); };
    gsvfs::hooks().list   = [](const std::string& p, std::vector<std::pair<std::string, bool>>& out) {
        std::vector<std::string> files;
        if (!FileSystem::assetList(assetPathOf(p).c_str(), files)) return false;
        for (auto& f : files) out.push_back({f, false});       // the NDK lists files, not sub-directories
        return true;
    };
    LOGI("VM files: assets://modules is read from the APK");
}

// [Export] support: the host's value provider, and the node a script is being constructed for
// (the VM calls the provider from INSIDE the constructor, before `Self` is injected).
ScriptBridge::ExportProvider& exportProvider() { static ScriptBridge::ExportProvider p; return p; }
const ScriptBridge::ExportProvider*& dataProvider() { static const ScriptBridge::ExportProvider* p = nullptr; return p; }   // set while a DataObject is constructed
NodeObject*& ctorOwner() { static NodeObject* n = nullptr; return n; }

Slot* resolve(ScriptHandle h) {
    if (!h.isValid()) return nullptr;
    auto& s = slots();
    if (h.index >= s.size()) return nullptr;
    Slot& sl = s[h.index];
    return (sl.occupied && sl.generation == h.generation) ? &sl : nullptr;
}

// ── Marshalling: Call <-> VM Values ─────────────────────────────────────────
class CallImpl final : public ScriptAPI::Call {
public:
    CallImpl(vector<Value>& a, bool instance) : a_(a), off_(instance ? 1 : 0) {}
    Value ret = Value::null_v();

    int ArgCount() const override { return (int)a_.size() - off_; }
    int   GetInt  (int i) const override { return (int)arg(i).toNumber(); }
    float GetFloat(int i) const override { return (float)arg(i).toNumber(); }
    bool  GetBool (int i) const override { return arg(i).isTruthy(); }
    string GetString(int i) const override { return GSMarshal<string>::fromValue(arg(i)); }
    ScriptAPI::Vec3 GetVec3(int i) const override {
        const SVec3 v0 = marshalFromValue<SVec3>(arg(i));
        const SVec3* v = &v0;
        return {v->x, v->y, v->z};
    }
    Node3D* GetNode(int i) const override {
        const Value& v = arg(i);
        if (v.type == VT::Null || !v.obj) return nullptr;
        return unwrapNative<Node3D>(v);
    }
    Node3D* Self() const override {
        if (off_ == 0 || a_.empty()) return nullptr;
        return unwrapNative<Node3D>(a_[0]);
    }
    void ReturnInt(int v) override        { ret = Value::fromInt((int32_t)v); }
    void ReturnFloat(float v) override    { ret = Value::fromFloat(v); }
    void ReturnBool(bool v) override      { ret = Value::fromBool(v); }
    void ReturnString(const string& v) override { ret = GSMarshal<string>::toValue(v); }
    void ReturnVec3(const ScriptAPI::Vec3& v) override { ret = marshalToValue<SVec3>(SVec3(v.x, v.y, v.z)); }
    void ReturnNode(Node3D* n) override { ReturnObject(n ? n->type->name : "Node3D", n); }   // the node's REAL struct: a Mesh3D comes back as a Mesh3D
    void ReturnObject(const char* cls, Node3D* n) override {
        if (!n) { ret = Value::null_v(); return; }
        GC* gc = gs_regbindings_detail::activeGC();
        ret = wrapNativeRef<Node3D>(*gc, cls, n);
    }
    void ReturnScript(ScriptHandle h) override {
        Slot* sl = resolve(h);
        ret = sl ? sl->inst : Value::null_v();          // instances are externally rooted for their whole life
    }
    // Arrays: every element is pinned while the array is assembled (a collection must not eat the
    // freshly wrapped views), then unpinned — the finished array is reachable from the return value.
    void ReturnObjects(const char* cls, const vector<Node3D*>& nodes) override {
        GC* gc = gs_regbindings_detail::activeGC();
        auto* arr = gc->make<ArrayObj>();
        gc->addExternalRoot(arr);
        vector<GCObject*> pinned;
        for (Node3D* n : nodes) {
            if (!n) continue;
            Value v = wrapNativeRef<Node3D>(*gc, cls, n);
            if (v.obj) { gc->addExternalRoot(v.obj); pinned.push_back(v.obj); }
            arr->items.push_back(v);
        }
        Value out; out.type = VT::Array; out.obj = arr;
        ret = out;
        for (GCObject* o : pinned) gc->removeExternalRoot(o);
        gc->removeExternalRoot(arr);
    }
    void ReturnScripts(const vector<ScriptHandle>& scripts) override {
        GC* gc = gs_regbindings_detail::activeGC();
        auto* arr = gc->make<ArrayObj>();
        gc->addExternalRoot(arr);
        for (auto& h : scripts) { Slot* sl = resolve(h); if (sl) arr->items.push_back(sl->inst); }
        Value out; out.type = VT::Array; out.obj = arr;
        ret = out;
        gc->removeExternalRoot(arr);
    }
private:
    const Value& arg(int i) const {
        int k = i + off_;
        if (i < 0 || k >= (int)a_.size())
            throw std::runtime_error("native call: script passed too few arguments (wanted #" + std::to_string(i) + ")");
        return a_[k];
    }
    vector<Value>& a_;
    int off_;
};

// Declarations for the string-keyed (ScriptAPI) bindings, grouped by class: the static services (Scene, Game, Physics,
// Anim, Lobby, Config, UI ...). Classes declared by an assets/api/*.gs file (the native node types, Transform, Vector3 ...)
// are skipped: their declaration is that file, not generated text. `declaredInFiles` = the class names those files define.
string declsFor(const vector<ScriptAPI::Binding>& bindings, const std::set<string>& declaredInFiles = {}) {
    vector<string> order;
    unordered_map<string, string> body;
    auto touch = [&](const string& c) { if (!body.count(c)) { order.push_back(c); body[c] = ""; } };
    std::set<string> seen;   // the compiler rejects two declarations with the same name + parameter count
    for (auto& b : bindings) {
        if (declaredInFiles.count(b.cls)) continue;
        touch(b.cls);
        if (!seen.insert(b.cls + "::" + b.name + "/" + std::to_string(b.params.size()) + (b.isStatic ? "s" : "i")).second) continue;
        auto tn = [](ScriptAPI::Type t, const string& cls) -> string {
            return (t == ScriptAPI::Type::Object && !cls.empty()) ? cls : string(ScriptAPI::TypeName(t)); };
        string line = string("    public ") + (b.isStatic ? "static " : "") + "native " + tn(b.ret, b.retCls) + " " + b.name + "(";
        for (size_t i = 0; i < b.params.size(); i++) {
            if (i) line += ", ";
            line += tn(b.params[i].type, b.paramCls[i]) + " " + b.paramNames[i];
        }
        line += ");\n";
        body[b.cls] += line;
    }
    string out;
    for (auto& c : order) out += "public native class " + c + " {\n" + body[c] + "}\n";
    return out;
}

// assets/api/index.txt lists the script-side declaration files (one `res://`-relative path per line, # = comment):
// Vector3.gs, Transform.gs, Node3D.gs ... NodeScript.gs. They are plain GScript, compiled in front of every script.
// ── Source assembly / compile ───────────────────────────────────────────────
struct Chunk { string label, text, className; int startLine = 1; };

string deriveClassName(const string& path) {
    size_t slash = path.find_last_of("/\\");
    string f = (slash == string::npos) ? path : path.substr(slash + 1);
    size_t dot = f.find_last_of('.');
    return (dot == string::npos) ? f : f.substr(0, dot);
}
bool validIdent(const string& s) {
    if (s.empty() || !(isalpha((unsigned char)s[0]) || s[0] == '_')) return false;
    for (char c : s) if (!(isalnum((unsigned char)c) || c == '_')) return false;
    return true;
}
bool readApiChunks(vector<Chunk>& out, std::set<string>& classesOut, string& err) {
    if (!gReader) { err = "no SourceReader set"; return false; }
    string index;
    if (!gReader("res://api/index.txt", index)) { err = "could not read res://api/index.txt (the script API declarations)"; return false; }
    size_t pos = 0;
    while (pos <= index.size()) {
        size_t nl = index.find('\n', pos);
        string line = index.substr(pos, nl == string::npos ? string::npos : nl - pos);
        pos = (nl == string::npos) ? index.size() + 1 : nl + 1;
        size_t a = line.find_first_not_of(" \t\r"), b = line.find_last_not_of(" \t\r");
        if (a == string::npos || line[a] == '#') continue;
        string path = "res://api/" + line.substr(a, b - a + 1);
        string text;
        if (!gReader(path.c_str(), text)) { err += path + ": could not read file\n"; continue; }
        // remember which classes the file declares (`native class Name`), so declsFor() does not declare them twice
        for (size_t p = text.find("native class "); p != string::npos; p = text.find("native class ", p + 1)) {
            size_t q = p + 13; size_t e = q;
            while (e < text.size() && (isalnum((unsigned char)text[e]) || text[e] == '_')) e++;
            if (e > q) classesOut.insert(text.substr(q, e - q));
        }
        out.push_back({path, text, "", 1});
    }
    return err.empty();
}

const Chunk* chunkForLine(const vector<Chunk>& cs, int line) {
    const Chunk* best = nullptr;
    for (auto& c : cs) if (c.startLine <= line) best = &c;
    return best;
}

bool splitFn(const string& full, string& cls, string& name, string& desc) {
    size_t cc = full.find("::");
    if (cc == string::npos) return false;
    size_t lp = full.find('(', cc);
    if (lp == string::npos) return false;
    size_t rp = full.find(')', lp);
    if (rp == string::npos) return false;
    cls = full.substr(0, cc);
    name = full.substr(cc + 2, lp - cc - 2);
    desc = full.substr(lp + 1, rp - lp - 1);
    return true;
}

// ── Packages ──────────────────────────────────────────────────────────────────
// Every source file declares its own `package` and `import`s:
//     assets/api/*.gs + the generated service declarations   package AlphaEngine;
//     assets/scripts/*.gs                                    package <the developer's own>;  import AlphaEngine;
// All of them are compiled as ONE unit made of package sections (`package A; ... package B; import A; ...`): a game's classes
// refer to each other in cycles, which loading one file at a time cannot do. `import <a package of this unit>;` loads nothing
// (vm_patches), `import lang;` / `import threading;` load modules from assets://modules.

// the `package X;` a source declares (first statement after comments), or ""
string declaredPackage(const string& text) {
    size_t i = 0, n = text.size();
    while (i < n) {
        while (i < n && isspace((unsigned char)text[i])) i++;
        if (text.compare(i, 2, "//") == 0) { while (i < n && text[i] != '\n') i++; continue; }
        if (text.compare(i, 2, "/*") == 0) { size_t e = text.find("*/", i + 2); i = e == string::npos ? n : e + 2; continue; }
        break;
    }
    if (text.compare(i, 8, "package ") != 0) return "";
    i += 8;
    while (i < n && isspace((unsigned char)text[i])) i++;
    size_t e = i;
    while (e < n && (isalnum((unsigned char)text[e]) || text[e] == '_' || text[e] == '.')) e++;
    return text.substr(i, e - i);
}
bool importsPackage(const string& text, const string& pkg) {
    const string want = "import " + pkg + ";";
    size_t p = 0;
    while ((p = text.find(want, p)) != string::npos) {
        size_t ls = text.rfind('\n', p); ls = ls == string::npos ? 0 : ls + 1;      // not inside a // comment
        if (text.find("//", ls) == string::npos || text.find("//", ls) > p) return true;
        p += want.size();
    }
    return false;
}

// Package rules, checked before compiling so the message names the file.
string checkPackages(const vector<Chunk>& chunks) {
    string err;
    for (auto& c : chunks) {
        string pkg = declaredPackage(c.text);
        if (c.className.empty()) {
            if (pkg != "AlphaEngine") err += c.label + ": engine API files must start with `package AlphaEngine;`\n";
        } else if (pkg.empty()) {
            err += c.label + ": a script must start with `package <YourPackageName>;` and `import AlphaEngine;`\n";
        } else if (pkg == "AlphaEngine") {
            err += c.label + ": `AlphaEngine` is the engine's own package: give your scripts a package name of your own\n";
        } else if (!importsPackage(c.text, "AlphaEngine")) {
            err += c.label + ": add `import AlphaEngine;` (the engine API: Vector3, NodeScript, Scene ...)\n";
        }
    }
    return err;
}

// A script file normally defines `public class <FileName>`. A file may instead declare only types: `public enum GameState {..}`
// in GameState.gs, `public struct Wave {..}` in Wave.gs. Such a file is compiled with everything else (any script can use the
// type) but is not a script class: it cannot be attached to a node.
bool declaresTypeNamed(const string& text, const string& name) {
    for (const char* kw : {"enum ", "struct "}) {
        const string want = string(kw) + name;
        for (size_t p = text.find(want); p != string::npos; p = text.find(want, p + 1)) {
            size_t e = p + want.size();
            if (e < text.size() && (isalnum((unsigned char)text[e]) || text[e] == '_')) continue;   // enum GameStateX
            size_t ls = text.rfind('\n', p); ls = ls == string::npos ? 0 : ls + 1;                    // not inside a // comment
            size_t c = text.find("//", ls);
            if (c != string::npos && c < p) continue;
            return true;
        }
    }
    return false;
}

// Compiles `chunks` (first chunk = engine API declarations) into a Program.
// `bindings` are registered as VM natives. On failure returns null + err.
// What a script class is, when the program is built: a source file of the scripts folder (label = its path) or, for a precompiled
// program, a class found in its class table (no source text then).
struct Cand { string className, label, text; };

unique_ptr<Program> makeProgram(RProgBC& prog, const vector<Cand>& cands, const vector<ScriptAPI::Binding>& bindings, string& err);
unique_ptr<Program> buildProgram(vector<Chunk>& chunks, const vector<ScriptAPI::Binding>& bindings, string& err, const string& savePath) {
    err.clear();
    installVmFiles();
    err = checkPackages(chunks);
    if (!err.empty()) return nullptr;

    // chunks = [generated static-service declarations] [assets/api/*.gs] [user scripts]; built by LoadScripts().

    string combined;
    int line = 1;
    for (auto& c : chunks) {
        c.startLine = line;
        combined += c.text;
        if (combined.empty() || combined.back() != '\n') combined += '\n';
        for (char ch : c.text) if (ch == '\n') line++;
        if (!c.text.empty() && c.text.back() != '\n') line++;
    }

    RProgBC prog;
    try {
        // Phase breadcrumbs (see ScriptCatalog::Compile) — the last one logged before a crash names the phase.
        LOGI("compile: lexing %d chunk(s), %d bytes", (int)chunks.size(), (int)combined.size());
        installVmFiles();
        Lexer lex(combined);
        auto tokens = lex.tokenize();
        LOGI("compile: %d tokens - parsing", (int)tokens.size());
        Parser parser(tokens);
        auto stmts = parser.parseProgram();
        LOGI("compile: parsed - semantic analysis");
        SemanticAnalyser sema;
        sema.setModuleSearchDir(kModuleDir);     // `import threading;` -> assets/modules/threading/*.gs
        sema.setProjectRoot(kProjectRoot);
        sema.run(stmts);
        LOGI("compile: sema ok - generating register bytecode");
        RegIRGen gen;
        gen.setModuleSearchDir(kModuleDir);
        gen.setProjectRoot(kProjectRoot);
        gen.setOptLevel(3);
        prog = gen.compile(stmts);
        LOGI("compile: bytecode ready");
        if (!savePath.empty()) {                 // ship THIS file instead of the sources (see ScriptCatalog)
            try { RegBytecode::save(prog, savePath); LOGI("compile: wrote %s", savePath.c_str()); }
            catch (const std::exception& e) { LOGW("compile: could not write %s: %s", savePath.c_str(), e.what()); }
        }
    } catch (const SemanticError& e) {
        for (auto& d : e.diags) {
            const Chunk* c = chunkForLine(chunks, d.line);
            char buf[64];
            snprintf(buf, sizeof buf, ":%d: ", c ? d.line - c->startLine + 1 : d.line);
            err += (c ? c->label : string("?")) + buf + d.message + "\n";
        }
        return nullptr;
    } catch (const std::exception& e) {
        // Parse errors carry no file name: re-parse each chunk alone to find the culprit.
        string which;
        for (auto& c : chunks) {
            try { Lexer l(c.text); auto t = l.tokenize(); Parser p(t); (void)p.parseProgram(); }
            catch (const std::exception&) { which = c.label + ": "; break; }
        }
        err = which + e.what() + "\n";
        return nullptr;
    }

    vector<Cand> cands;
    for (auto& c : chunks) if (!c.className.empty()) cands.push_back({c.className, c.label, c.text});
    return makeProgram(prog, cands, bindings, err);
}

// Front half of buildProgram() only: lex, parse, analyse, generate, SAVE. It builds no VM and registers nothing, so it leaves the
// running script system untouched (buildProgram's second half creates the VM and its native/struct tables - never call that twice).
static bool compileToFile(vector<Chunk>& chunks, const string& savePath, string& err) {
    try {
        string combined; int line = 1;
        for (auto& c : chunks) {
            c.startLine = line; combined += c.text;
            if (combined.empty() || combined.back() != '\n') combined += '\n';
            for (char ch : c.text) if (ch == '\n') line++;
            if (!c.text.empty() && c.text.back() != '\n') line++;
        }
        Lexer lex(combined); auto tokens = lex.tokenize();
        Parser parser(tokens); auto stmts = parser.parseProgram();
        SemanticAnalyser sema; sema.setModuleSearchDir(kModuleDir); sema.setProjectRoot(kProjectRoot); sema.run(stmts);
        RegIRGen gen; gen.setModuleSearchDir(kModuleDir); gen.setProjectRoot(kProjectRoot); gen.setOptLevel(3);
        RProgBC prog = gen.compile(stmts);
        RegBytecode::save(prog, savePath);
        return true;
    } catch (const SemanticError& e) {
        for (auto& d : e.diags) err += d.message + "\n";
    } catch (const std::exception& e) { err = e.what(); }
    return false;
}

// The second half of loading, shared by compiling from sources and loading a precompiled .gsrc: index the program, create the VM,
// register the natives. `prog` is consumed.
unique_ptr<Program> makeProgram(RProgBC& prog, const vector<Cand>& cands, const vector<ScriptAPI::Binding>& bindings, string& err) {
    // ── Index the compiled program (names only; done BEFORE the VM takes prog) ─
    struct Fn { string name, mangled; int argc; bool instance; };
    unordered_map<string, vector<Fn>> byClass;
    unordered_map<string, string> parentOf;
    bool hasStaticInit = false;
    for (auto& f : prog.functions) {
        if (f.name == "$staticInit()V") { hasStaticInit = true; continue; }
        string cls, name, desc;
        if (!splitFn(f.name, cls, name, desc)) continue;
        int n = (int)RegInterp::splitArgDescriptorsPublic(desc).size();
        bool inst = desc.compare(0, cls.size(), cls) == 0;   // first descriptor is the receiver's class
        byClass[cls].push_back({name, f.name, inst ? n - 1 : n, inst});
    }
    for (auto& ct : prog.classTable) parentOf[ct.classRef] = ct.parent;

    auto out = std::make_unique<Program>();
    out->parentOf = parentOf;

    for (const Cand& c : cands) {
        ClassInfo ci;
        ci.name = c.className;
        ci.ref  = "C" + c.className + ";";
        bool classExists = false;
        for (auto& ct : prog.classTable) if (ct.classRef == ci.ref) classExists = true;
        if (!classExists) {
            if (declaresTypeNamed(c.text, c.className)) continue;          // an enum / struct file: not a script class
            err += c.label + ": file must define `public class " + c.className + "` (class name = file name), or declare `enum " + c.className + "` / `struct " + c.className + "`\n";
            continue;
        }
        // No constructor-shape check: every class gets an implicit parameterless
        // constructor if it declares none (checked against the real VM — see
        // assets/api/NodeScript.gs), and the bridge always constructs with
        // zero arguments, so any script class can be attached to a node.
        // Walk the inheritance chain; derived methods win over base ones.
        string ref = ci.ref;
        for (int depth = 0; depth < 32 && !ref.empty() && ref != "CObject;"; depth++) {
            for (auto& f : byClass[ref]) {
                if (!f.instance || f.name == ".ctor" || (!f.name.empty() && f.name[0] == '$')) continue;
                if (!ci.methods.count(f.name)) ci.methods[f.name] = {f.mangled, f.argc};
            }
            auto it = parentOf.find(ref);
            ref = (it == parentOf.end()) ? "" : it->second;
        }
        for (auto& f : byClass[ci.ref]) if (!f.instance && f.name == "__AssetPackets") ci.assetPackets = {f.mangled, f.argc};
        for (int e = 0; e < EvCount; e++) {
            auto it = ci.methods.find(kEvName[e]);
            // Skip NodeScript's own un-overridden no-op (mangled name still starts with
            // "CNodeScript;::" if nothing more derived redefined it) — nothing to call.
            if (it != ci.methods.end() && it->second.mangled.rfind("CNodeScript;::", 0) != 0)
                ci.ev[e] = it->second;
        }
        out->classes[ci.name] = std::move(ci);
    }
    if (!err.empty()) return nullptr;
    for (auto& f : byClass["CEngineLoop;"])                       // static Frame(float dt) (instance methods are in `methods`; this is a static)
        if (!f.instance && f.name == "Frame") out->pump = {f.mangled, f.argc};

    // ── Create the VM and register natives ──────────────────────────────────
    try {
        out->vm.reset(new RegInterp(std::move(prog), kModuleDir, kProjectRoot));
        out->vm->setJitEnabled(false);   // no runtime-generated machine code on device (W^X / SELinux)
        Class::applyTo(*out->vm);        // Vector3
        // [Export] fields: ONE catch-all provider forwards every request to the host's ExportProvider.
        Exports::bindProvider([](const Exports::Request& r) -> std::optional<Value> {
            const ScriptBridge::ExportProvider* dp = dataProvider();
            auto& prov = dp ? *dp : exportProvider();
            if (!prov) return std::nullopt;
            ScriptBridge::ExportQuery q;
            q.className = r.className; q.fieldName = r.fieldName; q.typeName = r.typeName;
            q.key = r.key; q.owner = asObject<Node3D>(ctorOwner());   // per-node params exist for nodes only; a View-hosted script gets null
            ScriptBridge::ExportValue v;
            if (!prov(q, v)) return std::nullopt;
            switch (v.kind) {
                case ScriptBridge::ExportValue::Kind::Bool:   return Value::fromBool(v.b);
                case ScriptBridge::ExportValue::Kind::Int:    return Value::fromInt((int32_t)v.i);
                case ScriptBridge::ExportValue::Kind::Float:  return Value::fromFloat(v.f);
                case ScriptBridge::ExportValue::Kind::String: return GSMarshal<string>::toValue(v.s);
                case ScriptBridge::ExportValue::Kind::Vec3:   return marshalToValue<SVec3>(SVec3(v.v[0], v.v[1], v.v[2]));
                case ScriptBridge::ExportValue::Kind::Node: {
                    if (!v.node || !mainProg()) return std::nullopt;
                    return wrapNativeRef<NodeObject>(mainProg()->vm->gc(), v.node->type->name, v.node);
                }
                default: return std::nullopt;
            }
        });
        Exports::applyTo(*out->vm);
        for (auto& b : bindings) {
            string ref = "C" + b.cls + ";";
            out->vm->registerNativeClass(ref, false);
            auto sp = std::make_shared<ScriptAPI::Binding>(b);
            bool inst = !b.isStatic;
            out->vm->registerNativeMethod(ref, b.name, [sp, inst](vector<Value>& a) -> Value {
                CallImpl c(a, inst);
                sp->fn(c);
                return c.ret;
            });
        }
        if (hasStaticInit) out->vm->callByName("$staticInit()V", {});
    } catch (const std::exception& e) {
        err = string("VM setup failed: ") + e.what() + "\n";
        return nullptr;
    }
    return out;
}

// One script event call. Returns false on script exception (already logged).
bool invoke(Program& p, Slot* slotForErr, Value& inst, const MethodRef& m, vector<Value> extra) {
    vector<Value> args;
    args.reserve(1 + extra.size());
    args.push_back(inst);
    for (int i = 0; i < m.argc && i < (int)extra.size(); i++) args.push_back(extra[i]);
    try {
        CrashLog::Set2("script", m.mangled.c_str());      // a crash report names the script method that was running
        p.vm->callByName(m.mangled, std::move(args));
        CrashLog::Set("(engine)");
        return true;
    } catch (const GSException& e) {
        uint32_t n = slotForErr ? ++slotForErr->errCount : 1;
        if (n <= 3 || n % 300 == 0) {          // don't flood the log at 60 Hz
            LOGE("script error in %s (x%u): %s", m.mangled.c_str(), n, e.what());
            for (size_t i = 0; i < e.trace.size() && i < 6; i++) LOGE("    %s", e.trace[i].c_str());
        }
    } catch (const std::exception& e) {
        uint32_t n = slotForErr ? ++slotForErr->errCount : 1;
        if (n <= 3 || n % 300 == 0) LOGE("script error in %s (x%u): %s", m.mangled.c_str(), n, e.what());
    }
    return false;
}

// Constructs the script with ZERO arguments (every class has an implicit
// parameterless constructor if it declares none — see assets/api/NodeScript.gs
// comment) then injects `owner` directly into the new object's private
// `Self` field, mirroring exactly what the VM's own StFld bytecode op does
// (StructObj::fieldIndex+slots when present, else the fields map) — checked
// against the real VM before relying on it. This is why a script never
// writes a constructor: construction and wiring are two separate steps here,
// same as Unity, which populates a MonoBehaviour's `transform`/`gameObject`
// after creating it rather than through a constructor.
// `owner` is a Node3D or a View. The VM carries it as one raw pointer tagged with the object's REAL type name ("Mesh3D", "Button"):
// NodeObject is the first (only) base of both, so the address is the same whichever class reads it (UIBindings casts it to View*).
Value makeInstance(Program& p, ClassInfo& ci, NodeObject* owner, string& err) {
    GC& gc = p.vm->gc();
    Value nodeRef = wrapNativeRef<NodeObject>(gc, owner->type->name, owner);
    gc.addExternalRoot(nodeRef.obj);   // not reachable from anywhere until injected below
    Value inst = Value::null_v();
    try {
        ctorOwner() = owner;                         // [Export] providers see which node this is for
        inst = p.vm->pluginNewObject(ci.name, {});   // zero args
        ctorOwner() = nullptr;
        if (inst.type != VT::Null && inst.obj) {
            StructObj* obj = p.vm->pluginAsStruct(inst);
            bool viaSlot = false;
            if (obj->fieldIndex) {
                auto it = obj->fieldIndex->find("Self");
                if (it != obj->fieldIndex->end()) { obj->slots[it->second] = nodeRef; viaSlot = true; }
            }
            if (!viaSlot) obj->fields["Self"] = nodeRef;
        }
    } catch (const std::exception& e) {
        err = e.what();
    }
    ctorOwner() = nullptr;
    gc.removeExternalRoot(nodeRef.obj);
    return inst;
}

// A DataObject (Unity's ScriptableObject): same construction, no owner node; [Export] values come from the data provider.
Value makeDataInstance(Program& p, ClassInfo& ci, string& err) {
    Value inst = Value::null_v();
    try { ctorOwner() = nullptr; inst = p.vm->pluginNewObject(ci.name, {}); }
    catch (const std::exception& e) { err = e.what(); }
    return inst;
}

} // anonymous namespace

// =============================================================================
namespace ScriptBridge {

void SetSourceReader(SourceReader r) { BRIDGE_LOCK; gReader = r; }

bool Init() {
    BRIDGE_LOCK;
    if (gInitDone) return true;
    BindNativeClasses();   // Runtime/Binding.cpp: Vector3, Transform, Node3D and the structs that extend it
    gInitDone = true;
    LOGI("ScriptBridge: initialised (bridge API v%d)", kBridgeApiVersion);
    return true;
}

static void dropAll() {
    // Instances first (they root objects inside the VM), then the VM.
    for (auto& s : slots()) {
        if (s.occupied && s.prog && s.prog->vm && s.inst.obj) s.prog->vm->gc().removeExternalRoot(s.inst.obj);
        s.inst = Value::null_v();
        if (s.occupied) { s.occupied = false; s.generation++; }
    }
    mainProg().reset();
}

void Shutdown() {
    BRIDGE_LOCK;
    dropAll();
    slots().clear();
    LOGI("ScriptBridge: shut down");
}

bool IsLoaded() { BRIDGE_LOCK; return mainProg() != nullptr; }

void Pump(float dt) {
    BRIDGE_LOCK;
    Program* p = mainProg().get();
    if (!p || p->pump.mangled.empty() || !p->vm) return;
    try {
        vector<Value> args; args.push_back(Value::fromFloat(dt));
        p->vm->callByName(p->pump.mangled, std::move(args));
    } catch (const GSException& e) {
        static int n = 0; if (n++ < 5) LOGE("EngineLoop.Frame threw: %s", e.what());
    } catch (const std::exception& e) {
        static int n = 0; if (n++ < 5) LOGE("EngineLoop.Frame failed: %s", e.what());
    }
}
const string& LastError() { return gLastError; }

string GenerateApiDeclarations() {
    BRIDGE_LOCK;
    return "package AlphaEngine;\n" + declsFor(ScriptAPI::Bindings());   // the string-keyed services only; the rest is assets/api/*.gs
}

static string gCompiledOut;   // where LoadScripts() also writes the compiled program ("" = nowhere)
void SetCompiledOutput(const string& gsrcPath) { gCompiledOut = gsrcPath; }
static string gPerScriptDir;   // "" = no per-script .gsrc files
void SetCompiledScriptsDir(const string& dir) { gPerScriptDir = dir; }

static uint64_t fnv1a(uint64_t h, const string& t) { for (unsigned char c : t) { h ^= c; h *= 1099511628211ull; } return h; }

// A fingerprint of everything a compiled program was built against on the engine side: the generated declarations of the static
// services (the bindings) and the assets/api/*.gs files. A .gsrc made against another engine API must not be trusted blindly.
string ApiFingerprint() {
    BRIDGE_LOCK;
    vector<Chunk> apiChunks; std::set<string> apiClasses; string apiErr;
    uint64_t h = 1469598103934665603ull;
    h = fnv1a(h, "package AlphaEngine;\n" + declsFor(ScriptAPI::Bindings(), std::set<string>()));
    if (readApiChunks(apiChunks, apiClasses, apiErr)) for (auto& c : apiChunks) h = fnv1a(h, c.text);
    char buf[24]; snprintf(buf, sizeof buf, "%016llx", (unsigned long long)h);
    return buf;
}

// Loads a precompiled program (a .gsrc written by LoadScripts() through SetCompiledOutput) instead of compiling sources.
// `gsrcPath` may be res://scripts/game.gsrc (the APK) or a device path. The matching "<path>.api" fingerprint is compared and a
// mismatch is reported loudly (the program is still loaded: its natives are looked up by name, so many mismatches are harmless).
bool LoadCompiled(const char* gsrcPath) {
    BRIDGE_LOCK;
    if (!gInitDone) Init();
    dropAll();
    gLastError.clear();
    installVmFiles();
    RProgBC prog;
    try { prog = RegBytecode::load(gsrcPath); }
    catch (const std::exception& e) { gLastError = string(gsrcPath) + ": " + e.what(); LOGE("ScriptBridge: %s", gLastError.c_str()); return false; }
    string sidecar;
    if (gsvfs::readFile(string(gsrcPath) + ".api", sidecar)) {
        while (!sidecar.empty() && isspace((unsigned char)sidecar.back())) sidecar.pop_back();
        const string now = ApiFingerprint();
        if (sidecar != now) LOGW("ScriptBridge: %s was compiled against another engine API (file %s, engine %s): recompile the scripts and ship the new .gsrc", gsrcPath, sidecar.c_str(), now.c_str());
    } else LOGW("ScriptBridge: %s.api is missing - cannot check the engine API version", gsrcPath);

    // every class of the program is a candidate script class (there are no source files to name them)
    vector<Cand> cands;
    for (auto& ct : prog.classTable) {
        const string& ref = ct.classRef;                                        // "CPlayerMover;"
        if (ref.size() < 3 || ref.front() != 'C' || ref.back() != ';') continue;
        string name = ref.substr(1, ref.size() - 2);
        if (!validIdent(name)) continue;
        cands.push_back({name, string(gsrcPath) + ":" + name, ""});
    }
    string err;
    unique_ptr<Program> p = makeProgram(prog, cands, ScriptAPI::Bindings(), err);
    if (!p) { gLastError = err; LOGE("ScriptBridge: %s: could not set up the VM:\n%s", gsrcPath, err.c_str()); return false; }
    mainProg() = std::move(p);
    LOGI("ScriptBridge: loaded precompiled %s (%d class(es))", gsrcPath, (int)mainProg()->classes.size());
    return true;
}

#ifdef ALPHA_DEBUG_LOG
// Each user script compiled on its own, together with the scripts it names (found by identifier = another script's class name,
// transitively), into <gPerScriptDir>/<Class>.gsrc. Each file is a program that can be loaded alone.
static void writePerScriptGsrc(vector<Chunk> chunks, size_t firstUser, string outDir) {
    // type name -> the script (file) class that declares it. A file may declare more than the class named after it (`enum EnemyState` in
    // Enemy.gs, `static class Feedback` in FeedbackHud.gs ...): a script naming such a type needs THAT file in its sub-program.
    unordered_map<string, string> owner;
    for (size_t i = firstUser; i < chunks.size(); i++) {
        owner[chunks[i].className] = chunks[i].className;
        const string& t = chunks[i].text; string prev; size_t a = 0, n = t.size();
        while (a < n) {
            if (isalpha((unsigned char)t[a]) || t[a] == '_') {
                size_t b = a; while (b < n && (isalnum((unsigned char)t[b]) || t[b] == '_')) b++;
                string w = t.substr(a, b - a);
                if (prev == "class" || prev == "enum" || prev == "struct") owner.emplace(w, chunks[i].className);
                prev = w; a = b;
            } else a++;
        }
    }
    auto refsOf = [&](const string& text) {
        std::set<string> out; size_t i = 0, n = text.size();
        while (i < n) {
            if (isalpha((unsigned char)text[i]) || text[i] == '_') {
                size_t j = i; while (j < n && (isalnum((unsigned char)text[j]) || text[j] == '_')) j++;
                auto it = owner.find(text.substr(i, j - i)); if (it != owner.end()) out.insert(it->second);
                i = j;
            } else i++;
        }
        return out;
    };
    int ok = 0, failed = 0;
    for (size_t u = firstUser; u < chunks.size(); u++) {
        std::set<string> need = {chunks[u].className}; vector<string> todo = {chunks[u].className};
        while (!todo.empty()) {
            string c = todo.back(); todo.pop_back();
            for (size_t k = firstUser; k < chunks.size(); k++) if (chunks[k].className == c)
                for (const string& r : refsOf(chunks[k].text)) if (need.insert(r).second) todo.push_back(r);
        }
        vector<Chunk> sub(chunks.begin(), chunks.begin() + firstUser);
        for (size_t k = firstUser; k < chunks.size(); k++) if (need.count(chunks[k].className)) sub.push_back(chunks[k]);
        string e; const string path = outDir + "/" + chunks[u].className + ".gsrc";
        if (compileToFile(sub, path, e)) { ok++; ::chmod(path.c_str(), 0666); }
        else { failed++; LOGW("per-script .gsrc: %s did not compile on its own: %s", chunks[u].className.c_str(), e.substr(0, 200).c_str()); }
    }
    LOGW("per-script .gsrc: %d written, %d failed (%s)", ok, failed, outDir.c_str());
}
#endif

bool LoadScripts(const vector<string>& files) {
    BRIDGE_LOCK;
    if (!gInitDone) Init();
    dropAll();
    gLastError.clear();

    if (!gReader) { gLastError = "no SourceReader set (ScriptBridge::SetSourceReader)"; LOGE("%s", gLastError.c_str()); return false; }

    vector<Chunk> chunks;
    vector<Chunk> apiChunks; std::set<string> apiClasses; string apiErr;
    if (!readApiChunks(apiChunks, apiClasses, apiErr)) { gLastError = apiErr; LOGE("ScriptBridge: %s", apiErr.c_str()); return false; }
    // The engine side is ONE package, AlphaEngine: the api/*.gs files (each starts with `package AlphaEngine;`) plus the generated
    // declarations of the static services (Scene, Game, Physics, Anim, Lobby, Config, UI ...).
    chunks.push_back({"<engine services>", "package AlphaEngine;\n" + declsFor(ScriptAPI::Bindings(), apiClasses), "", 1});
    for (auto& c : apiChunks) chunks.push_back(c);

    std::unordered_set<string> seen;
    for (auto& path : files) {
        string cls = deriveClassName(path);
        if (!validIdent(cls)) { gLastError += path + ": file name is not a valid class name\n"; continue; }
        if (!seen.insert(cls).second) { gLastError += path + ": duplicate script class name '" + cls + "'\n"; continue; }
        string text;
        if (!gReader(path.c_str(), text)) { gLastError += path + ": could not read file\n"; continue; }
        chunks.push_back({path, text, cls, 1});
    }
    if (!gLastError.empty()) { LOGE("ScriptBridge: %s", gLastError.c_str()); return false; }

    string err;
    unique_ptr<Program> prog = buildProgram(chunks, ScriptAPI::Bindings(), err, gCompiledOut);
    if (!prog) {
        gLastError = err;
        LOGE("ScriptBridge: script compile failed:\n%s", err.c_str());
        return false;
    }
    mainProg() = std::move(prog);
    LOGI("ScriptBridge: compiled %d script class(es) into one VM", (int)mainProg()->classes.size());
#ifdef ALPHA_DEBUG_LOG
    if (!gPerScriptDir.empty()) {   // off the load path: the game starts without waiting for N extra compiles
        std::thread(writePerScriptGsrc, chunks, 1 + apiChunks.size(), gPerScriptDir).detach();
    }
#endif
    return true;
}

static ScriptHandle instantiateByClass(const string& className, const char* what, NodeObject* owner) {
    Program* p = mainProg().get();
    if (!p) { LOGE("ScriptBridge: Instantiate('%s') before LoadScripts()", what); return kInvalidScriptHandle; }
    auto it = p->classes.find(className);
    if (it == p->classes.end()) {
        LOGE("ScriptBridge: '%s' was not passed to LoadScripts() (is it in assets/scripts/ and in the compiled game.gsrc?)", what);
        return kInvalidScriptHandle;
    }
    string err;
    Value inst = owner ? makeInstance(*p, it->second, owner, err) : makeDataInstance(*p, it->second, err);
    if (inst.type == VT::Null || !inst.obj) {
        LOGE("ScriptBridge: could not construct '%s': %s", it->second.name.c_str(), err.c_str());
        return kInvalidScriptHandle;
    }
    p->vm->gc().addExternalRoot(inst.obj);   // instance must outlive GC cycles between frames

    auto& S = slots();
    uint32_t idx = (uint32_t)S.size();
    for (uint32_t i = 0; i < S.size(); i++) if (!S[i].occupied) { idx = i; break; }
    if (idx == S.size()) { S.push_back({}); S.back().generation = 0; }
    Slot& sl = S[idx];
    sl.prog = p; sl.ci = &it->second; sl.inst = inst; sl.occupied = true; sl.errCount = 0;
    sl.generation++;
    if (sl.generation == 0) sl.generation = 1;
    return {idx, sl.generation};
}

ScriptHandle Instantiate(const char* gsFilePath, NodeObject* owner) {
    BRIDGE_LOCK;
    if (!gsFilePath || !owner) return kInvalidScriptHandle;
    return instantiateByClass(deriveClassName(gsFilePath), gsFilePath, owner);
}

ScriptHandle InstantiateClass(const char* className, NodeObject* owner) {
    BRIDGE_LOCK;
    if (!className || !owner) return kInvalidScriptHandle;
    return instantiateByClass(className, className, owner);
}

ScriptHandle InstantiateData(const char* className, const ExportProvider& values) {
    BRIDGE_LOCK;
    if (!className) return kInvalidScriptHandle;
    dataProvider() = &values;
    ScriptHandle h = instantiateByClass(className, className, nullptr);
    dataProvider() = nullptr;
    return h;
}

std::string AssetPacketsOf(const std::string& cls) {
    BRIDGE_LOCK;
    Program* p = mainProg().get(); if (!p) return "";
    auto it = p->classes.find(cls);
    if (it == p->classes.end() || it->second.assetPackets.mangled.empty()) return "";
    try {
        Value v = p->vm->callByName(it->second.assetPackets.mangled, {});
        return GSMarshal<string>::fromValue(v);
    } catch (const std::exception& e) { LOGE("AssetPacketsOf(%s): %s", cls.c_str(), e.what()); }
    return "";
}

bool ReadAssetText(const char* resPath, std::string& out) { BRIDGE_LOCK; return gReader && gReader(resPath, out); }

void Release(ScriptHandle h) {
    BRIDGE_LOCK;
    Slot* s = resolve(h);
    if (!s) return;
    if (s->prog && s->prog->vm && s->inst.obj) s->prog->vm->gc().removeExternalRoot(s->inst.obj);
    s->inst = Value::null_v();
    s->occupied = false;
    s->generation++;
}

bool IsValid(ScriptHandle h) { BRIDGE_LOCK; return resolve(h) != nullptr; }

static void fire(ScriptHandle h, int ev, float dt, const TDWorld::CollisionInfo* info) {
    BRIDGE_LOCK;
    Slot* s = resolve(h);
    if (!s) return;
    const MethodRef& m = s->ci->ev[ev];
    if (m.mangled.empty()) return;
    vector<Value> extra;
    if (evTakesDt(ev))         extra.push_back(Value::fromFloat(dt));
    else if (evTakesOther(ev)) {
        extra.push_back(info ? wrapNativeRef<TDWorld::CollisionInfo>(s->prog->vm->gc(), "CollisionInfo", const_cast<TDWorld::CollisionInfo*>(info))
                             : Value::null_v());
    }
    invoke(*s->prog, s, s->inst, m, std::move(extra));
}

void CallAwake      (ScriptHandle h)           { fire(h, EvAwake,  0, nullptr); }
void CallStart      (ScriptHandle h)           { fire(h, EvStart,  0, nullptr); }
void CallUpdate     (ScriptHandle h, float dt) { fire(h, EvUpdate, dt, nullptr); }
void CallFixedUpdate(ScriptHandle h, float dt) { fire(h, EvFixed,  dt, nullptr); }
void CallLateUpdate (ScriptHandle h, float dt) { fire(h, EvLate,   dt, nullptr); }
void CallDestroy    (ScriptHandle h)           { fire(h, EvDestroy, 0, nullptr); }
void CallMove       (ScriptHandle h)           { fire(h, EvMove,    0, nullptr); }

void CallContact(ScriptHandle h, ContactEvent e, const TDWorld::CollisionInfo& info) {
    static const int map[] = { EvColEnter, EvColStay, EvColExit, EvTrigEnter, EvTrigStay, EvTrigExit };
    fire(h, map[(int)e], 0, &info);
}

void SetExportProvider(ExportProvider p) { BRIDGE_LOCK; exportProvider() = std::move(p); }

static bool classDerivesFrom(Program& p, const string& ref, const string& target) {
    string cur = ref;
    for (int d = 0; d < 32 && !cur.empty(); d++) {
        if (cur == target) return true;
        auto it = p.parentOf.find(cur);
        cur = (it == p.parentOf.end()) ? "" : it->second;
    }
    return false;
}

bool KnowsScriptClass(const string& cls) {
    BRIDGE_LOCK;
    Program* p = mainProg().get();
    return p && p->classes.count(cls) > 0 && cls != "NodeScript" && cls != "Component";
}

NodeObject* OwnerOf(ScriptHandle h) {
    BRIDGE_LOCK;
    Slot* s = resolve(h);
    if (!s || !s->prog || s->inst.type == VT::Null || !s->inst.obj) return nullptr;
    StructObj* obj = s->prog->vm->pluginAsStruct(s->inst);
    Value* selfV = nullptr;
    if (obj->fieldIndex) {
        auto it = obj->fieldIndex->find("Self");
        if (it != obj->fieldIndex->end()) selfV = &obj->slots[it->second];
    }
    if (!selfV) { auto f = obj->fields.find("Self"); if (f != obj->fields.end()) selfV = &f->second; }
    if (!selfV || selfV->type == VT::Null || !selfV->obj) return nullptr;
    return unwrapNative<NodeObject>(*selfV);
}

vector<ScriptHandle> FindScripts(const string& cls, NodeObject* node) {
    BRIDGE_LOCK;
    vector<ScriptHandle> out;
    Program* p = mainProg().get();
    if (!p) return out;
    auto cit = p->classes.find(cls);
    if (cit == p->classes.end()) return out;
    const string target = cit->second.ref;
    auto& S = slots();
    for (uint32_t i = 0; i < S.size(); i++) {
        Slot& sl = S[i];
        if (!sl.occupied || !sl.ci || !classDerivesFrom(*p, sl.ci->ref, target)) continue;
        ScriptHandle h{i, sl.generation};
        if (node && OwnerOf(h) != node) continue;
        out.push_back(h);
    }
    return out;
}

bool HasMethod(ScriptHandle h, const char* method) {
    BRIDGE_LOCK;
    Slot* s = resolve(h);
    return s && method && s->ci->methods.count(method) > 0;
}

bool SendMessage(ScriptHandle h, const char* method) {
    BRIDGE_LOCK;
    Slot* s = resolve(h);
    if (!s || !method) return false;
    auto it = s->ci->methods.find(method);
    if (it == s->ci->methods.end() || it->second.argc != 0) return false;
    return invoke(*s->prog, s, s->inst, it->second, {});
}


} // namespace ScriptBridge
