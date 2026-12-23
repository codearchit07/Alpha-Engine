
#pragma once
#include "gs_ast.h"
#include "gs_packages.h"
#include "gs_vfs.h"
#include <iostream>
#include <sstream>
#include <algorithm>
#include <dirent.h>
#include <sys/stat.h>
#include <fstream>

enum class DiagLevel { Info, Warning, Error };

struct Diagnostic {
    DiagLevel   level;
    int         line;
    string      message;

    string      code;
    int         col{0};
    int         spanLen{0};
    string      expected;
    string      found;
    string      hint;

    string toString() const {
        const char* lvl = level == DiagLevel::Error   ? "error"
                        : level == DiagLevel::Warning ? "warning" : "info";
        if (!code.empty())
            return "[" + string(lvl) + " " + code + " L" + to_string(line) + "] " + message;
        return "[" + string(lvl) + " L" + to_string(line) + "] " + message;
    }

    string toRichString(const string& filename, const vector<string>& sourceLines) const {
        const char* lvl = level == DiagLevel::Error   ? "error"
                        : level == DiagLevel::Warning ? "warning" : "info";
        std::ostringstream out;
        out << lvl << (code.empty() ? "" : "[" + code + "]") << ": " << message << "\n";
        out << "File : " << filename << "\n";
        out << "Line : " << line << "\n";
        if (col > 0) out << "Col  : " << col << "\n";
        out << "\n";
        if (col > 0 && line >= 1 && (size_t)line <= sourceLines.size()) {
            const string& srcLine = sourceLines[line - 1];
            out << "    " << srcLine << "\n";
            out << "    " << string((size_t)(col - 1), ' ')
                << string((size_t)std::max(1, spanLen), '^') << "\n";
            out << "\n";
        }
        if (!expected.empty() || !found.empty()) {
            if (!expected.empty()) out << "Expected : " << expected << "\n";
            if (!found.empty())    out << "Found    : " << found << "\n";
            out << "\n";
        }
        if (!hint.empty()) {
            out << "Hint:\n  " << hint << "\n";
        }
        return out.str();
    }
};

class SemanticError : public runtime_error {
public:
    vector<Diagnostic> diags;
    explicit SemanticError(vector<Diagnostic> d)
        : runtime_error("Semantic analysis failed with " + to_string(d.size()) + " error(s)"),
          diags(move(d)) {}
};

enum class SymKind { Variable, Function, Class, Struct, Extension, Native };

struct Symbol {
    SymKind kind;
    string  name;
    string  typeName;
    bool    isConst{false};
    bool    isStatic{false};
    int     declLine{0};
    vector<string> typeArgs{};   // explicit type arguments of the declared type, e.g. Box<int> -> {"int"}
};

class SymbolTable {
    vector<unordered_map<string, Symbol>> scopes_;
public:
    void push() { scopes_.emplace_back(); }
    void pop()  { if (!scopes_.empty()) scopes_.pop_back(); }

    bool declare(Symbol sym) {
        if (scopes_.empty()) return false;
        auto& top = scopes_.back();
        if (top.count(sym.name)) return false;
        top[sym.name] = move(sym);
        return true;
    }

    const Symbol* lookup(const string& name) const {
        for (int i = (int)scopes_.size() - 1; i >= 0; --i) {
            auto it = scopes_[i].find(name);
            if (it != scopes_[i].end()) return &it->second;
        }
        return nullptr;
    }

    bool inScope(const string& name) const {
        if (scopes_.empty()) return false;
        return scopes_.back().count(name) > 0;
    }
};

struct SemaContext {
    string currentClass;
    string currentFunc;
    string currentReturnType;
    unordered_map<string, unordered_map<string, vector<const FuncStmt*>>> classMethodSigs;
    vector<string> currentMethodTypeParams;   // method-level generics: T identity<T>(T)
    bool   inStaticMethod{false};
    int    asyncResultArgs{0};    // type arguments of the current async method's Task<...> (0: plain Task)
    bool   inAsync{false};        // inside an `async` method (`await` allowed)
    bool   inGenerator{false};    // inside an iterator method (`yield` allowed)
    bool   inLoop{false};
    bool   inUnsafe{false};
    bool   inFallbackBlock{false};
    string fallbackReturnType;
    int    fallbackReturnLine{0};
    bool   fallbackSawReturn{false};
    bool   currentClassIsUnsafe{false};

    unordered_map<string, string>                          classBase;
    unordered_map<string, unordered_map<string, string>>   classMembers;
    unordered_map<string, vector<string>>                  structFields;
    unordered_map<string, vector<string>>                  extensionMethods;
    unordered_set<string>                                  knownFunctions;
    unordered_map<string, pair<int,int>>                   functionArity;
    unordered_set<string>                                  knownEnums;
    unordered_set<string>                                  knownDelegates;
    unordered_set<string>                                  importedClassNames;
    unordered_map<string, string>                           namespaceAliases;
    bool                                                     hasWildcardUse = false;
    unordered_map<string, string>                           delegateReturnType;

    unordered_map<string, bool>            classIsAbstract;
    unordered_map<string, bool>            classIsSealed;
    unordered_map<string, bool>            classIsUnsafe;
    unordered_map<string, bool>            classIsStaticClass;
    unordered_set<string>                  structClasses;      // `struct` types: value types (no `new`, never null)
    unordered_map<string, unordered_set<string>> classFieldNames;
    unordered_map<string, unordered_set<string>> classPrivateFieldNames;
    unordered_map<string, unordered_set<string>> classStaticFieldNames;
    unordered_map<string, bool>            classHasInstanceMember;
    unordered_map<string, int>             classLine;
    unordered_map<string, vector<string>>  classInterfaces;
    unordered_map<string, vector<string>>  classTypeParams;
    unordered_map<string, unordered_map<string, vector<string>>> classFieldTypeArgs;   // class -> field -> Box<int> args
    unordered_map<string, int>             classCtorCount;
    unordered_map<string, bool>            classHasZeroArityCtor;
    unordered_map<string, unordered_set<string>> classFinalMethods;
    unordered_map<string, unordered_set<string>> classAbstractMethods;
    unordered_map<string, unordered_set<string>> classOwnMethods;
    unordered_map<string, unordered_set<string>> classReadonlyFields;
    unordered_map<string, unordered_set<string>> classNativeMethods;

    unordered_map<string, vector<string>>  ifaceBaseInterfaces;
    unordered_map<string, vector<string>>  ifaceMethods;
};

class SemanticAnalyser {
    vector<Diagnostic> diags_;
    SymbolTable        sym_;
    SemaContext        ctx_;
    string projectRoot_;
    string moduleSearchDir_ = "./module";

public:
    void setProjectRoot(string p) { projectRoot_ = move(p); }
    void setModuleSearchDir(string p) { moduleSearchDir_ = move(p); }
private:
    static bool fileExists(const string& path) { return gsvfs::exists(path); }

    void scanInterfacesFromUsing(const string& ns, unordered_set<string>& visited) {
        string relPath = ns;
        for (auto& c : relPath) if (c == '.') c = '/';
        string path;
        string projSrcPath = projectRoot_ + "/" + relPath + ".gs";
        string sysSrcPath = moduleSearchDir_ + "/" + relPath + ".gs";
        if (!projectRoot_.empty() && fileExists(projSrcPath)) path = projSrcPath;
        else if (fileExists(sysSrcPath)) path = sysSrcPath;
        else return;
        if (visited.count(path)) return;
        visited.insert(path);
        std::stringstream ss; { string _s; if (!gsvfs::readFile(path, _s)) return; ss << _s; }
        try {
            Lexer lex(ss.str());
            auto tokens = lex.tokenize();
            Parser parser(tokens);
            auto stmts = parser.parseProgram();
            for (auto& s : stmts) {
                if (auto* iface = dynamic_cast<const InterfaceDeclStmt*>(s.get())) {
                    ctx_.ifaceBaseInterfaces[iface->name] = iface->baseInterfaces;
                    for (auto& m : iface->methods) ctx_.ifaceMethods[iface->name].push_back(m.name);
                } else if (auto* cls = dynamic_cast<const ClassDeclStmt*>(s.get())) {
                    for (auto& m : cls->members)
                        if (m.kind == ClassMember::Kind::Field && m.isReadonly)
                            ctx_.classReadonlyFields[cls->name].insert(m.fieldName);
                    if (cls->visibility == ClassVisibility::Public && !ctx_.classMembers.count(cls->name)) {
                        ctx_.importedClassNames.insert(cls->name);
                        ctx_.classMembers[cls->name];
                        ctx_.classIsStaticClass[cls->name] = cls->isStaticClass;
                        if (cls->isStruct) ctx_.structClasses.insert(cls->name);
                        ctx_.classCtorCount[cls->name] = (int)cls->ctors.size();
                        bool hasZeroArity = false;
                        for (auto& c : cls->ctors) {
                            size_t required = 0;
                            for (auto& p : c.params) if (!p.defaultExpr) ++required;
                            if (required == 0) hasZeroArity = true;
                        }
                        ctx_.classHasZeroArityCtor[cls->name] = hasZeroArity;
                        if (!cls->baseList.empty()) {
                            vector<string> ifaces;
                            string baseClassName;
                            for (auto& name : cls->baseList) {
                                if (ctx_.ifaceMethods.count(name)) ifaces.push_back(name);
                                else if (baseClassName.empty()) baseClassName = name;
                            }
                            ctx_.classBase[cls->name] = baseClassName;
                            ctx_.classInterfaces[cls->name] = ifaces;
                        } else if (cls->name != "Object" && !cls->isStaticClass) {
                            ctx_.classBase[cls->name] = "Object";
                        }
                        for (auto& m : cls->members) {
                            if (!m.isPublic) continue;
                            if (!m.isStatic) ctx_.classHasInstanceMember[cls->name] = true;
                            if (m.kind == ClassMember::Kind::Field) {
                                ctx_.classMembers[cls->name][m.fieldName] = m.fieldType;
                                if (!m.fieldTypeArgs.empty()) ctx_.classFieldTypeArgs[cls->name][m.fieldName] = m.fieldTypeArgs;
                                ctx_.classFieldNames[cls->name].insert(m.fieldName);
                                if (m.isStatic) ctx_.classStaticFieldNames[cls->name].insert(m.fieldName);
                            } else if (m.kind == ClassMember::Kind::Property && m.property) {
                                ctx_.classMembers[cls->name][m.property->name] = m.property->typeName;
                            } else if (m.kind == ClassMember::Kind::Method && m.method) {
                                ctx_.classMembers[cls->name][m.method->name] = m.method->returnType;
                                ctx_.classOwnMethods[cls->name].insert(m.method->name);
                                if (m.isFinal) ctx_.classFinalMethods[cls->name].insert(m.method->name);
                            }
                        }
                    }
                } else if (auto* u = dynamic_cast<const ImportStmt*>(s.get())) {
                    for (auto& m : packageModules(u->ns)) scanInterfacesFromUsing(m.second, visited);
                }
            }
        } catch (...) {  }
    }

    // Modules ("api.Vector3") of package `ns`: the files declaring `package ns;` anywhere under the project root, plus the folder `ns`.
    vector<pair<string,string>> packageModules(const string& ns) const {
        vector<pair<string,string>> out;
        unordered_set<string> seen;
        for (auto& cn : packageClassNames(ns)) if (seen.insert(ns + "." + cn).second) out.push_back({cn, ns + "." + cn});
        if (!projectRoot_.empty())
            for (auto& e : gspkg::filesOf(projectRoot_, moduleSearchDir_, ns))
                if (!ownClasses_.count(e.cls) && seen.insert(e.module).second) out.push_back({e.cls, e.module});
        return out;
    }
    unordered_set<string> ownClasses_;                       // classes declared by the file being analysed

    // Class names that make up package `ns` (a folder): compiled .gsrc in the module
    // dir, plus .gsrc/.gs in the project dir.
    vector<string> packageClassNames(const string& ns) const {
        string rel = ns;
        for (auto& c : rel) if (c == '.') c = '/';
        vector<string> out;
        unordered_set<string> seen;
        auto scan = [&](const string& dir, bool allowSource) {
            std::vector<std::pair<string, bool>> ents;
            if (!gsvfs::listDir(dir, ents)) return;
            for (auto& en : ents) {
                string f = en.first, base;
                if (f.size() > 5 && f.substr(f.size() - 5) == ".gsrc") base = f.substr(0, f.size() - 5);
                else if (allowSource && f.size() > 3 && f.substr(f.size() - 3) == ".gs") base = f.substr(0, f.size() - 3);
                if (!base.empty() && seen.insert(base).second) out.push_back(base);
            }
        };
        scan(moduleSearchDir_ + "/" + rel, true);
        scan(projectRoot_ + "/" + rel, true);
        return out;
    }

    void error  (int line, const string& msg) { diags_.push_back({DiagLevel::Error,   line, msg}); }
    void warning(int line, const string& msg) { diags_.push_back({DiagLevel::Warning, line, msg}); }
    void richError(int line, int col, int spanLen, const string& code, const string& msg,
                    const string& expected = "", const string& found = "", const string& hint = "") {
        Diagnostic d{DiagLevel::Error, line, msg};
        d.code = code; d.col = col; d.spanLen = spanLen;
        d.expected = expected; d.found = found; d.hint = hint;
        diags_.push_back(move(d));
    }
    void richWarning(int line, int col, int spanLen, const string& code, const string& msg,
                      const string& expected = "", const string& found = "", const string& hint = "") {
        Diagnostic d{DiagLevel::Warning, line, msg};
        d.code = code; d.col = col; d.spanLen = spanLen;
        d.expected = expected; d.found = found; d.hint = hint;
        diags_.push_back(move(d));
    }
    void info   (int line, const string& msg) { diags_.push_back({DiagLevel::Info,    line, msg}); }

    void checkAttributes(const AttributeList& attrs, int line, bool allowNomangle, bool allowAsm,
                          bool isClassLevel = false);

    void collectTopLevel(const vector<unique_ptr<Stmt>>& stmts);
    void checkOOPRules();
    bool ancestorHasMethod(const string& className, const string& methodName,
                            bool* isFinal = nullptr) const;
    bool isGenericClass(const string& c) const { auto it = ctx_.classTypeParams.find(c); return it != ctx_.classTypeParams.end() && !it->second.empty(); }
    bool classChainHasMember(const string& className, const string& name) const {
        unordered_set<string> seen;
        for (string cur = className; !cur.empty() && !seen.count(cur); ) {
            seen.insert(cur);
            auto it = ctx_.classMembers.find(cur);
            if (it != ctx_.classMembers.end() && it->second.count(name)) return true;
            auto bIt = ctx_.classBase.find(cur);
            cur = (bIt != ctx_.classBase.end()) ? bIt->second : "";
        }
        return false;
    }
    bool classChainHasField(const string& className, const string& name) const {
        unordered_set<string> seen;
        for (string cur = className; !cur.empty() && !seen.count(cur); ) {
            seen.insert(cur);
            auto it = ctx_.classFieldNames.find(cur);
            if (it != ctx_.classFieldNames.end() && it->second.count(name)) return true;
            auto bIt = ctx_.classBase.find(cur);
            cur = (bIt != ctx_.classBase.end()) ? bIt->second : "";
        }
        return false;
    }
    string findPrivateFieldOwner(const string& className, const string& name) const {
        unordered_set<string> seen;
        for (string cur = className; !cur.empty() && !seen.count(cur); ) {
            seen.insert(cur);
            auto pit = ctx_.classPrivateFieldNames.find(cur);
            if (pit != ctx_.classPrivateFieldNames.end() && pit->second.count(name)) return cur;
            auto fit = ctx_.classFieldNames.find(cur);
            if (fit != ctx_.classFieldNames.end() && fit->second.count(name)) return "";
            auto bIt = ctx_.classBase.find(cur);
            cur = (bIt != ctx_.classBase.end()) ? bIt->second : "";
        }
        return "";
    }
    bool classChainHasStaticField(const string& className, const string& name) const {
        unordered_set<string> seen;
        for (string cur = className; !cur.empty() && !seen.count(cur); ) {
            seen.insert(cur);
            auto it = ctx_.classStaticFieldNames.find(cur);
            if (it != ctx_.classStaticFieldNames.end() && it->second.count(name)) return true;
            auto bIt = ctx_.classBase.find(cur);
            cur = (bIt != ctx_.classBase.end()) ? bIt->second : "";
        }
        return false;
    }
    bool collectInterfaceMethods(const string& ifaceName, unordered_set<string>& out,
                                  unordered_set<string>& visiting) const;
    void computeEffectiveAbstract(const string& className, unordered_set<string>& stillAbstract) const;

    void analyseStmt     (const Stmt*);
    void analyseFunc     (const FuncStmt*);
    void analyseClass    (const ClassDeclStmt*);
    void analyseInterface(const InterfaceDeclStmt*);
    void analyseExtension(const ExtensionStmt*);
    void analyseStruct   (const StructDeclStmt*);
    void analyseVarDecl  (const VarStmt*);
    void analyseIf       (const IfStmt*);
    void analyseWhile    (const WhileStmt*);
    void analyseFor      (const ForStmt*);
    void analyseReturn   (const ReturnStmt*);
    void analyseBlock    (const BlockStmt*);
    void analyseAsmStmt  (const AsmStmt*);
    void analyseTryCatch (const TryCatchStmt*);
    void analyseThrow    (const ThrowStmt*);
    void analyseExprStmt (const ExprStmt*);

    string analyseExpr      (const Expr*);
    static bool isBuiltinGenericType(const string& n) {
        return n=="List"||n=="Dictionary"||n=="Tuple"||n=="Iterable"||n=="Array";
    }
    static bool isSysBuiltin(const string& n) {
        return n=="Print"||n=="Println"||n=="Input"||n=="Exit"||n=="Sleep";
    }
    string analyseCall      (const CallExpr*);
    string checkMethodCall  (const CallExpr*, const string& cls, const string& mname, const vector<string>& argTypes, const vector<string>* recvArgs = nullptr);
    string lastFieldObjType_;
    vector<string> lastObjTypeArgs_;                // type arguments of the receiver just analysed by analyseField
    const Expr* retArgsFor_{nullptr};  vector<string> retTypeArgs_;       // type arguments of a call's result
    const Expr* fieldArgsFor_{nullptr}; vector<string> fieldResultArgs_;  // type arguments of a field access result
    vector<string> typeArgsOfNow(const Expr* x);
    string analyseBinary    (const BinaryExpr*);
    string analyseAssign    (const AssignExpr*);
    string analyseField     (const FieldExpr*);
    string analyseTernary   (const TernaryExpr*);
    string analyseNullCoalesce(const NullCoalesceExpr*);
    string analyseNamespaced(const NamespacedExpr*);

    void analyseClassMember(const ClassMember& m, const string& className);
    void checkOverride     (const string& methodName, int line);
    void checkNoOverride   (const string& methodName, int line);

    bool typesCompatible(const string& a, const string& b) const;
    bool classIsA        (const string& sub, const string& super) const;
    bool isNumericType  (const string& t) const;
    bool isPrimitiveType(const string& t) const;
    bool isKnownType    (const string& t) const;

    bool blockAlwaysReturns(const vector<unique_ptr<Stmt>>& body) const;
    bool stmtAlwaysReturns (const Stmt* s) const;

public:
    void run(const vector<unique_ptr<Stmt>>& stmts);

    bool printDiagnostics() const {
        bool hasError = false;
        for (auto& d : diags_) {
            cerr << d.toString() << "\n";
            if (d.level == DiagLevel::Error) hasError = true;
        }
        return hasError;
    }

    const vector<Diagnostic>& diagnostics() const { return diags_; }
};

inline void SemanticAnalyser::run(const vector<unique_ptr<Stmt>>& stmts) {
    sym_.push();

    bool declaresObjectLocally = false;
    for (auto& s : stmts)
        if (auto* c = dynamic_cast<const ClassDeclStmt*>(s.get()))
            if (c->name == "Object") { declaresObjectLocally = true; break; }
    if (!declaresObjectLocally) {
        ctx_.importedClassNames.insert("Object");
        ctx_.classMembers["Object"]["ToString"] = "string";
        ctx_.classMembers["Object"]["Equals"] = "bool";
        ctx_.classMembers["Object"]["HashCode"] = "int";
        ctx_.classMembers["Object"]["GetClassName"] = "string";
        ctx_.classOwnMethods["Object"].insert("ToString");
        ctx_.classOwnMethods["Object"].insert("Equals");
        ctx_.classOwnMethods["Object"].insert("HashCode");
        ctx_.classOwnMethods["Object"].insert("GetClassName");
    }

    bool importSystem = false;
    ownClasses_.clear();
    for (auto& s : stmts) if (auto* c = dynamic_cast<const ClassDeclStmt*>(s.get())) ownClasses_.insert(c->name);
    // ENGINE PATCH: packages declared in this same source are part of the unit (see RegIRGen::compile)
    unordered_set<string> unitPackages;
    for (auto& s : stmts) if (auto* pk = dynamic_cast<const PackageStmt*>(s.get())) unitPackages.insert(pk->name);
    for (auto& s : stmts) {
        // implicit import of the file's own package
        if (auto* pk = dynamic_cast<const PackageStmt*>(s.get()))
            { if (!unitPackages.count(pk->name)) for (auto& m : packageModules(pk->name)) ctx_.importedClassNames.insert(m.first); }
    }
    for (auto& s : stmts) {
        if (auto* u = dynamic_cast<const ImportStmt*>(s.get())) {
            if (u->ns == "System") importSystem = true;
            if (unitPackages.count(u->ns)) continue;
            for (auto& m : packageModules(u->ns)) ctx_.importedClassNames.insert(m.first);
        } else if (dynamic_cast<const UseWildcardStmt*>(s.get())) {
            ctx_.hasWildcardUse = true;
        }
    }

    {
        unordered_set<string> visitedInterfaceScanFiles;
        for (auto& s : stmts) {
            const string* pkgName = nullptr;
            if (auto* u = dynamic_cast<const ImportStmt*>(s.get())) pkgName = &u->ns;
            else if (auto* pk = dynamic_cast<const PackageStmt*>(s.get())) pkgName = &pk->name;       // own package: siblings are visible too
            if (pkgName && unitPackages.count(*pkgName)) pkgName = nullptr;
            if (pkgName) for (auto& m : packageModules(*pkgName)) scanInterfacesFromUsing(m.second, visitedInterfaceScanFiles);
        }
    }

    static const vector<string> sysBuiltins = {
        "TimeMilli","TimeNano","Sleep","Print","Println","Input","Exit",
        "GetEnv","Argc","Argv","MemAlloc","MemFree","MemCopy","MemSet",
        "HashOf",
    };
    static const vector<string> strBuiltins = {
        "Format","Concat","Length","Parse","FromInt","FromFloat","FromBool",
    };
    for (auto& n : sysBuiltins)
        sym_.declare({SymKind::Native, "System::" + n, "auto", false, true, 0});
    for (auto& n : strBuiltins)
        sym_.declare({SymKind::Native, "String::" + n, "String", false, true, 0});

    if (importSystem)
        for (auto& n : sysBuiltins)
            sym_.declare({SymKind::Native, n, "auto", false, true, 0});

    for (auto& bi : vector<string>{
            "len","typeof","str",
            "int","long","float","double","bool","assert",
            "__print","__println","__input","__sqrt","__floor","__ceil",
            "__abs","__sin","__cos","__tan","__pow","__log","__exp","__mod",
            "Sqrt","Floor","Ceil","Abs","Sin","Cos","Tan","Pow","Log","Exp",
            "Min","Max","Round","Trunc",
            "gc_collect","gc_heap_used","gc_heap_size","gc_object_count",
            "gc_collections","gc_bytes_allocated","__gs_is_instance_of"})
        sym_.declare({SymKind::Native, bi, "auto", false, true, 0});

    collectTopLevel(stmts);

    checkOOPRules();

    for (auto& s : stmts) analyseStmt(s.get());

    sym_.pop();

    bool hasErrors = false;
    for (auto& d : diags_) if (d.level == DiagLevel::Error) { hasErrors = true; break; }
    if (hasErrors) throw SemanticError(diags_);
}

inline void SemanticAnalyser::collectTopLevel(const vector<unique_ptr<Stmt>>& stmts) {
    for (auto& st : stmts) {
        if (auto* fn = dynamic_cast<const FuncStmt*>(st.get())) {
            ctx_.knownFunctions.insert(fn->name);
            sym_.declare({SymKind::Function, fn->name, fn->returnType, false, false, fn->line});
            int minArgs = 0, maxArgs = (int)fn->params.size();
            for (auto& p : fn->params) if (!p.defaultExpr) minArgs++;
            ctx_.functionArity[fn->name] = {minArgs, maxArgs};
        } else if (auto* cls = dynamic_cast<const ClassDeclStmt*>(st.get())) {
            sym_.declare({SymKind::Class, cls->name, cls->name, false, false, cls->line});
            ctx_.classBase[cls->name] = cls->baseClass;
            ctx_.classIsAbstract[cls->name] = cls->isAbstract;
            ctx_.classIsSealed[cls->name]   = cls->isSealed;
            ctx_.classIsUnsafe[cls->name]   = cls->isUnsafe;
            ctx_.classIsStaticClass[cls->name] = cls->isStaticClass;
            if (cls->isStruct) ctx_.structClasses.insert(cls->name);
            ctx_.classLine[cls->name]       = cls->line;
            ctx_.classInterfaces[cls->name] = cls->interfaces;
            ctx_.classTypeParams[cls->name] = cls->typeParams;
            ctx_.classCtorCount[cls->name]  = (int)cls->ctors.size();
            bool hasZeroArity = false;
            for (auto& c : cls->ctors) {
                size_t required = 0;
                for (auto& p : c.params) if (!p.defaultExpr) ++required;
                if (required == 0) hasZeroArity = true;
            }
            ctx_.classHasZeroArityCtor[cls->name] = hasZeroArity;

            ctx_.classMembers[cls->name];
            ctx_.classHasInstanceMember[cls->name] = false;

            for (auto& m : cls->members) {
                if (!m.isStatic) ctx_.classHasInstanceMember[cls->name] = true;
                if (m.kind == ClassMember::Kind::Field) {
                    ctx_.classMembers[cls->name][m.fieldName] = m.fieldType;
                    if (!m.fieldTypeArgs.empty()) ctx_.classFieldTypeArgs[cls->name][m.fieldName] = m.fieldTypeArgs;
                    ctx_.classFieldNames[cls->name].insert(m.fieldName);
                    if (m.isStatic) ctx_.classStaticFieldNames[cls->name].insert(m.fieldName);
                    if (m.isReadonly) ctx_.classReadonlyFields[cls->name].insert(m.fieldName);
                    if (!m.isPublic) ctx_.classPrivateFieldNames[cls->name].insert(m.fieldName);
                }
                else if (m.kind == ClassMember::Kind::Property && m.property)
                    ctx_.classMembers[cls->name][m.property->name] = m.property->typeName;
                else if (m.kind == ClassMember::Kind::Method && m.method) {
                    ctx_.classMembers[cls->name][m.method->name] = m.method->returnType;
                    ctx_.classOwnMethods[cls->name].insert(m.method->name);
                    ctx_.classMethodSigs[cls->name][m.method->name].push_back(m.method.get());
                    if (m.isAbstract) ctx_.classAbstractMethods[cls->name].insert(m.method->name);
                    if (m.isFinal)    ctx_.classFinalMethods[cls->name].insert(m.method->name);
                    if (m.method->isNative) ctx_.classNativeMethods[cls->name].insert(m.method->name);
                    if (!m.isAbstract && !m.method->isNative)
                        ctx_.knownFunctions.insert(cls->name + "__" + m.method->name);
                    {
                        int minArgs = 0, maxArgs = (int)m.method->params.size();
                        for (auto& p : m.method->params) if (!p.defaultExpr) minArgs++;
                        auto ait = ctx_.functionArity.find(m.method->name);
                        if (ait != ctx_.functionArity.end()) {
                            minArgs = std::min(minArgs, ait->second.first);
                            maxArgs = std::max(maxArgs, ait->second.second);
                        }
                        ctx_.functionArity[m.method->name] = {minArgs, maxArgs};
                    }
                } else if (m.kind == ClassMember::Kind::AsmMethod && m.asmMethod) {
                    ctx_.classMembers[cls->name][m.asmMethod->name] = m.asmMethod->returnType;
                    ctx_.classOwnMethods[cls->name].insert(m.asmMethod->name);
                    ctx_.knownFunctions.insert(cls->name + "__" + m.asmMethod->name);
                }
            }
        } else if (auto* iface = dynamic_cast<const InterfaceDeclStmt*>(st.get())) {
            sym_.declare({SymKind::Class, iface->name, iface->name, false, false, iface->line});
            ctx_.ifaceBaseInterfaces[iface->name] = iface->baseInterfaces;
            for (auto& m : iface->methods) ctx_.ifaceMethods[iface->name].push_back(m.name);
        } else if (auto* en = dynamic_cast<const EnumDeclStmt*>(st.get())) {
            ctx_.knownEnums.insert(en->name);
        } else if (auto* del = dynamic_cast<const DelegateDeclStmt*>(st.get())) {
            ctx_.knownDelegates.insert(del->name);
            ctx_.delegateReturnType[del->name] = del->returnType;
        } else if (auto* st2 = dynamic_cast<const StructDeclStmt*>(st.get())) {
            sym_.declare({SymKind::Struct, st2->name, st2->name, false, false, st2->line});
            for (auto& f : st2->fields) ctx_.structFields[st2->name].push_back(f.name);
        } else if (auto* ext = dynamic_cast<const ExtensionStmt*>(st.get())) {
            for (auto& m : ext->methods) {
                if (m.kind == ClassMember::Kind::Method && m.method) {
                    ctx_.extensionMethods[ext->targetType].push_back(m.method->name);
                    string mangled = "__ext_" + ext->targetType + "__" + m.method->name;
                    ctx_.knownFunctions.insert(mangled);
                    sym_.declare({SymKind::Function, mangled, m.method->returnType, false, false, m.method->line});
                }
            }
        }
    }

    for (auto& st : stmts) {
        auto* cls = dynamic_cast<const ClassDeclStmt*>(st.get());
        if (!cls) continue;
        if (cls->baseList.empty()) {
            if (cls->name != "Object" && !cls->isStaticClass) ctx_.classBase[cls->name] = "Object";
            continue;
        }
        vector<string> ifaces;
        string baseClassName;
        for (auto& name : cls->baseList) {
            if (ctx_.ifaceMethods.count(name)) ifaces.push_back(name);
            else if (baseClassName.empty()) baseClassName = name;
        }
        if (baseClassName.empty() && cls->name != "Object" && !cls->isStaticClass)
            baseClassName = "Object";
        ctx_.classBase[cls->name] = baseClassName;
        ctx_.classInterfaces[cls->name] = ifaces;
    }
}

inline bool SemanticAnalyser::ancestorHasMethod(const string& className, const string& methodName,
                                                 bool* isFinal) const {
    unordered_set<string> seen;
    string cur = className;
    while (true) {
        auto it = ctx_.classBase.find(cur);
        if (it == ctx_.classBase.end() || it->second.empty()) break;
        cur = it->second;
        if (seen.count(cur)) break;
        seen.insert(cur);
        auto ownIt = ctx_.classOwnMethods.find(cur);
        if (ownIt != ctx_.classOwnMethods.end() && ownIt->second.count(methodName)) {
            if (isFinal) {
                auto finIt = ctx_.classFinalMethods.find(cur);
                *isFinal = finIt != ctx_.classFinalMethods.end() && finIt->second.count(methodName);
            }
            return true;
        }
    }
    unordered_set<string> chainSeen;
    for (string c = className; !c.empty() && !chainSeen.count(c); ) {
        chainSeen.insert(c);
        auto ifIt = ctx_.classInterfaces.find(c);
        if (ifIt != ctx_.classInterfaces.end()) {
            unordered_set<string> ifMethods;
            unordered_set<string> visiting;
            for (auto& iface : ifIt->second)
                collectInterfaceMethods(iface, ifMethods, visiting);
            if (ifMethods.count(methodName)) return true;
        }
        auto bIt = ctx_.classBase.find(c);
        c = (bIt != ctx_.classBase.end()) ? bIt->second : "";
    }
    return false;
}

inline bool SemanticAnalyser::collectInterfaceMethods(const string& ifaceName,
                                                        unordered_set<string>& out,
                                                        unordered_set<string>& visiting) const {
    if (visiting.count(ifaceName)) return false;
    visiting.insert(ifaceName);
    auto mIt = ctx_.ifaceMethods.find(ifaceName);
    if (mIt != ctx_.ifaceMethods.end())
        for (auto& m : mIt->second) out.insert(m);
    auto bIt = ctx_.ifaceBaseInterfaces.find(ifaceName);
    if (bIt != ctx_.ifaceBaseInterfaces.end())
        for (auto& b : bIt->second) collectInterfaceMethods(b, out, visiting);
    return true;
}

inline void SemanticAnalyser::computeEffectiveAbstract(const string& className,
                                                         unordered_set<string>& stillAbstract) const {
    vector<string> chain;
    unordered_set<string> seen;
    for (string cur = className; !cur.empty() && !seen.count(cur); ) {
        chain.push_back(cur);
        seen.insert(cur);
        auto it = ctx_.classBase.find(cur);
        cur = (it != ctx_.classBase.end()) ? it->second : "";
    }
    for (auto rit = chain.rbegin(); rit != chain.rend(); ++rit) {
        auto ownIt = ctx_.classOwnMethods.find(*rit);
        if (ownIt == ctx_.classOwnMethods.end()) continue;
        auto absIt = ctx_.classAbstractMethods.find(*rit);
        for (auto& name : ownIt->second) {
            bool isAbs = absIt != ctx_.classAbstractMethods.end() && absIt->second.count(name);
            if (isAbs) stillAbstract.insert(name);
            else       stillAbstract.erase(name);
        }
    }
}

inline void SemanticAnalyser::checkOOPRules() {
    for (auto& [name, isAbstract] : ctx_.classIsAbstract) {
        int line = ctx_.classLine.count(name) ? ctx_.classLine[name] : 0;

        bool isStaticCls = ctx_.classIsStaticClass.count(name) && ctx_.classIsStaticClass[name];
        bool hasInstanceMember = ctx_.classHasInstanceMember.count(name) && ctx_.classHasInstanceMember[name];
        if (!isAbstract && !isStaticCls && hasInstanceMember && ctx_.classCtorCount[name] == 0)
            richError(line, 0, 0, "E0101", "Class '" + name + "' has no constructor",
                      "", "", "Declare at least one constructor, or use 'public " + name
                      + "() = default;' for the compiler-generated default.");

        const string& base = ctx_.classBase[name];
        if (!base.empty() && ctx_.classIsSealed.count(base) && ctx_.classIsSealed[base])
            richError(line, 0, 0, "", "Cannot inherit from sealed class '" + base + "'");

        auto ownIt = ctx_.classOwnMethods.find(name);
        if (ownIt != ctx_.classOwnMethods.end()) {
            for (auto& methodName : ownIt->second) {
                bool baseIsFinal = false;
                bool hasAncestor = ancestorHasMethod(name, methodName, &baseIsFinal);
                if (hasAncestor && baseIsFinal)
                    richError(line, 0, 0, "E0402", "Cannot override final method '" + methodName + "'");
            }
        }

        if (!isAbstract) {
            unordered_set<string> stillAbstract;
            computeEffectiveAbstract(name, stillAbstract);
            for (auto& m : stillAbstract)
                richError(line, 0, 0, "E0405", "Class '" + name + "' must implement abstract method '" + m + "'");
        }

        unordered_set<string> required;
        unordered_set<string> visitedIfaces;
        {
            unordered_set<string> chainSeen;
            for (string cur = name; !cur.empty() && !chainSeen.count(cur); ) {
                chainSeen.insert(cur);
                auto ifIt = ctx_.classInterfaces.find(cur);
                if (ifIt != ctx_.classInterfaces.end())
                    for (auto& iface : ifIt->second) collectInterfaceMethods(iface, required, visitedIfaces);
                auto bIt = ctx_.classBase.find(cur);
                cur = (bIt != ctx_.classBase.end()) ? bIt->second : "";
            }
        }
        if (!required.empty() && !isAbstract) {
            unordered_set<string> stillAbstract;
            computeEffectiveAbstract(name, stillAbstract);
            unordered_set<string> allMethods;
            unordered_set<string> chainSeen2;
            for (string cur = name; !cur.empty() && !chainSeen2.count(cur); ) {
                chainSeen2.insert(cur);
                auto ownIt2 = ctx_.classOwnMethods.find(cur);
                if (ownIt2 != ctx_.classOwnMethods.end())
                    for (auto& m : ownIt2->second) allMethods.insert(m);
                auto bIt2 = ctx_.classBase.find(cur);
                cur = (bIt2 != ctx_.classBase.end()) ? bIt2->second : "";
            }
            for (auto& m : required) {
                bool implemented = allMethods.count(m) && !stillAbstract.count(m);
                if (!implemented)
                    richError(line, 0, 0, "E0501", "Interface method '" + m + "' not implemented by class '" + name + "'");
            }
        }
    }
}

inline void SemanticAnalyser::checkAttributes(const AttributeList& attrs, int line,
                                               bool allowNomangle, bool allowAsm,
                                               bool isClassLevel)
{
    static const unordered_set<string> known = { "compile", "asm", "Unsafe", "nomangle", "inline" };
    for (auto& a : attrs) {
        if (a.bracketed) {
            if (a.name == "compile" && count(a.args.begin(), a.args.end(), "nomangle"))
                richError(line, 0, 0, "E0805", "[@compile(nomangle)] syntax has been removed in v9",
                          "", "", "Use @nomangle inside an @Unsafe class instead.");
            else if (a.name == "asm")
                richError(line, 0, 0, "E0806", "[@asm(...)] syntax has been removed in v9",
                          "", "", "Use @asm inside an @Unsafe class instead.");
            else if (a.name == "TypeArgs" || a.name == "AssetPackets") { /* ENGINE: [TypeArgs] is still the way a native generic method receives its type name */ }
            else
                richWarning(line, 0, 0, "", "[@" + a.name + "(...)] bracketed attribute syntax is removed in v9");
            continue;
        }
        if (!known.count(a.name))
            richWarning(line, 0, 0, "", "Unknown attribute '@" + a.name + "' — ignoring");

        if (a.name == "Unsafe") {
            if (!isClassLevel)
                richError(line, 0, 0, "E0804", "@Unsafe annotation can only be applied to classes.");
            continue;
        }
        if (a.name == "nomangle" && !ctx_.currentClassIsUnsafe)
            richError(line, 0, 0, "E0803", "@nomangle decorator is not allowed outside of an @Unsafe class.");
        if (a.name == "asm" && !ctx_.currentClassIsUnsafe)
            richError(line, 0, 0, "E0802", "@asm decorator is not allowed outside of an @Unsafe class.");
    }
}

inline void SemanticAnalyser::analyseStmt(const Stmt* s) {
    if (!s) return;
    if (auto* x = dynamic_cast<const FuncStmt*>(s))      { analyseFunc(x);       return; }
    if (auto* x = dynamic_cast<const ClassDeclStmt*>(s)) { analyseClass(x);      return; }
    if (auto* x = dynamic_cast<const InterfaceDeclStmt*>(s)) { analyseInterface(x); return; }
    if (auto* x = dynamic_cast<const ExtensionStmt*>(s)) { analyseExtension(x);  return; }
    if (auto* x = dynamic_cast<const StructDeclStmt*>(s)){ analyseStruct(x);     return; }
    if (auto* x = dynamic_cast<const VarStmt*>(s))       { analyseVarDecl(x);    return; }
    if (auto* x = dynamic_cast<const IfStmt*>(s))        { analyseIf(x);         return; }
    if (auto* x = dynamic_cast<const WhileStmt*>(s))     { analyseWhile(x);      return; }
    if (auto* x = dynamic_cast<const ForStmt*>(s))       { analyseFor(x);        return; }
    if (auto* x = dynamic_cast<const ReturnStmt*>(s))    { analyseReturn(x);     return; }
    if (auto* x = dynamic_cast<const BlockStmt*>(s))     { analyseBlock(x);      return; }
    if (auto* x = dynamic_cast<const YieldStmt*>(s)) {
        if (!ctx_.inGenerator) richError(x->line, x->col, 0, "GS0306", "'yield' can only be used inside an iterator method");
        if (x->val) analyseExpr(x->val.get());
        return;
    }
    if (auto* x = dynamic_cast<const ForRangeStmt*>(s)) {
        sym_.push();
        string iterType = x->varType.empty() ? "long" : x->varType;
        sym_.declare({SymKind::Variable, x->var, iterType, false, false, x->line});
        if (x->start) analyseExpr(x->start.get());
        if (x->end)   analyseExpr(x->end.get());
        if (x->step)  analyseExpr(x->step.get());
        bool wasInLoop = ctx_.inLoop; ctx_.inLoop = true;
        if (x->body) analyseStmt(x->body.get());
        ctx_.inLoop = wasInLoop;
        sym_.pop();
        return;
    }
    if (auto* x = dynamic_cast<const ForEachStmt*>(s)) {
        sym_.push();
        string elemType = x->varType.empty() ? "auto" : x->varType;
        sym_.declare({SymKind::Variable, x->var, elemType, false, false, x->line});
        if (x->iterable) analyseExpr(x->iterable.get());
        bool wasInLoop = ctx_.inLoop; ctx_.inLoop = true;
        if (x->body) analyseStmt(x->body.get());
        ctx_.inLoop = wasInLoop;
        sym_.pop();
        return;
    }
    if (auto* x = dynamic_cast<const TryCatchStmt*>(s))  { analyseTryCatch(x);   return; }
    if (auto* x = dynamic_cast<const ThrowStmt*>(s))     { analyseThrow(x);      return; }
    if (auto* x = dynamic_cast<const ExprStmt*>(s))      { analyseExprStmt(x);   return; }
    if (dynamic_cast<const BreakStmt*>(s)) {
        if (!ctx_.inLoop) richError(s->line, 0, 0, "", "'break' outside of loop");
        return;
    }
    if (dynamic_cast<const ContinueStmt*>(s)) {
        if (!ctx_.inLoop) richError(s->line, 0, 0, "", "'continue' outside of loop");
        return;
    }
    if (dynamic_cast<const PrintStmt*>(s)) {
        auto* ps = dynamic_cast<const PrintStmt*>(s);
        if (ps->val) analyseExpr(ps->val.get());
        return;
    }
}

inline void SemanticAnalyser::analyseFunc(const FuncStmt* fn) {
    checkAttributes(fn->attrs, fn->line, true, false);

    string prevFunc       = ctx_.currentFunc;
    string prevReturnType = ctx_.currentReturnType;
    ctx_.currentFunc      = fn->name;
    ctx_.currentReturnType = fn->returnType;

    sym_.push();
    for (auto& p : fn->params)
        sym_.declare({SymKind::Variable, p.name, p.typeAnnot, p.isConst, false, fn->line, p.typeArgs});

    for (size_t i = 0; i < fn->body.size(); ++i) {
        analyseStmt(fn->body[i].get());
        if (i + 1 < fn->body.size() && stmtAlwaysReturns(fn->body[i].get()))
            richWarning(fn->body[i + 1]->line, 0, 0, "", "Unreachable code after return/break/continue");
    }

    if (!fn->returnType.empty() && fn->returnType != "void") {
        if (!blockAlwaysReturns(fn->body))
            richError(fn->line, 0, 0, "E0303", "Function '" + fn->name
                + "' has return type '" + fn->returnType
                + "' but doesn't return a value on all paths.",
                "", "", "Add a return statement covering every path (e.g. an 'else' branch, or a trailing return).");
    }

    sym_.pop();
    ctx_.currentFunc      = prevFunc;
    ctx_.currentReturnType = prevReturnType;
}

inline void SemanticAnalyser::analyseClass(const ClassDeclStmt* cls) {
    if (cls->isStruct && !cls->isNative)
        for (auto& ct : cls->ctors)
            if (!ct.isDefault)
                richError(ct.line, 0, 0, "GS0215", "struct '" + cls->name + "' cannot declare a constructor",
                          "", "constructor", "A struct is initialised with " + cls->name + "{...}; put the logic in a method.");
    checkAttributes(cls->attrs, cls->line, false, false, true);

    unordered_map<string, unordered_set<int>> seenMethodArities;
    unordered_map<string, string> seenKind;
    for (auto& m : cls->members) {
        string mname;
        if (m.kind == ClassMember::Kind::Field)      mname = m.fieldName;
        else if (m.kind == ClassMember::Kind::Property && m.property) mname = m.property->name;
        else if (m.kind == ClassMember::Kind::Method && m.method)     mname = m.method->name;
        else if (m.kind == ClassMember::Kind::AsmMethod && m.asmMethod) mname = m.asmMethod->name;
        if (mname.empty()) continue;
        if (m.kind == ClassMember::Kind::Method && m.method) {
            int arity = (int)m.method->params.size();
            auto& arities = seenMethodArities[mname];
            if (arities.count(arity))
                richError(cls->line, 0, 0, "", "Duplicate method '" + mname + "' with the same "
                          "parameter count (" + to_string(arity) + ") in class '" + cls->name + "'",
                          "", "", "Overloads of '" + mname + "' must differ in parameter COUNT — "
                          "GScript resolves overloads by arity, not by parameter type, so two "
                          "methods with the same name and the same number of parameters (even if "
                          "the parameter types differ) are rejected as a duplicate declaration.");
            arities.insert(arity);
            auto kit = seenKind.find(mname);
            if (kit != seenKind.end() && kit->second != "method")
                richError(cls->line, 0, 0, "", "Duplicate member '" + mname + "' in class '" + cls->name + "'");
            seenKind[mname] = "method";
        } else {
            if (seenKind.count(mname))
                richError(cls->line, 0, 0, "", "Duplicate member '" + mname + "' in class '" + cls->name + "'");
            seenKind[mname] = "other";
        }
    }

    string prevClass = ctx_.currentClass;
    bool   prevUnsafe = ctx_.currentClassIsUnsafe;
    ctx_.currentClass = cls->name;
    ctx_.currentClassIsUnsafe = cls->isUnsafe;

    for (auto& m : cls->members) analyseClassMember(m, cls->name);

    bool baseHasZeroArityCtor = cls->baseClass.empty()
        || (ctx_.classHasZeroArityCtor.count(cls->baseClass) && ctx_.classHasZeroArityCtor[cls->baseClass]);
    {
        static const unordered_set<string> builtinExcBases = {
            "Exception", "ArithmeticException", "DivisionByZeroException",
            "NullReferenceException", "IndexOutOfBoundsException",
            "NativeMethodNotFoundException", "InvalidCastException", "AssertionError", "NumberFormatException"
        };
        if (builtinExcBases.count(cls->baseClass)) baseHasZeroArityCtor = true;
    }
    for (auto& c : cls->ctors) {
        if (!cls->baseClass.empty() && !c.hasBaseCall && !baseHasZeroArityCtor)
            richError(c.line, 0, 0, "E0103", "Constructor of '" + cls->name + "' must explicitly call ': base(...)'",
                      "", "", "Parent class '" + cls->baseClass + "' has no default constructor.");
        if (c.isDefault) continue;
        sym_.push();
        sym_.declare({SymKind::Variable, "this", cls->name, false, false, c.line});
        for (auto& p : c.params)
            sym_.declare({SymKind::Variable, p.name, p.typeAnnot, p.isConst, false, c.line, p.typeArgs});
        for (auto& a : c.baseArgs) analyseExpr(a.get());
        string prevFunc = ctx_.currentFunc, prevRet = ctx_.currentReturnType;
        ctx_.currentFunc = cls->name + "::<ctor>";
        ctx_.currentReturnType = "void";
        for (auto& s : c.body) analyseStmt(s.get());
        ctx_.currentFunc = prevFunc; ctx_.currentReturnType = prevRet;
        sym_.pop();
    }

    if (cls->hasStaticInit) {
        bool prevInStatic = ctx_.inStaticMethod;
        ctx_.inStaticMethod = true;
        sym_.push();
        string prevFunc = ctx_.currentFunc, prevRet = ctx_.currentReturnType;
        ctx_.currentFunc = cls->name + "::<cctor>";
        ctx_.currentReturnType = "void";
        for (auto& s : cls->staticInitStmts) analyseStmt(s.get());
        ctx_.currentFunc = prevFunc; ctx_.currentReturnType = prevRet;
        sym_.pop();
        ctx_.inStaticMethod = prevInStatic;
    }

    ctx_.currentClass = prevClass;
    ctx_.currentClassIsUnsafe = prevUnsafe;
}

inline void SemanticAnalyser::analyseInterface(const InterfaceDeclStmt* iface) {
    for (auto& m : iface->methods)
        if (!m.returnType.empty() && !isKnownType(m.returnType))
            richWarning(m.line, 0, 0, "", "Unknown return type '" + m.returnType + "' for interface method '" + m.name + "'");
}

inline void SemanticAnalyser::analyseClassMember(const ClassMember& m, const string& className) {
    bool prevStatic = ctx_.inStaticMethod;

    if (m.kind == ClassMember::Kind::Field) {
        if (!m.fieldType.empty() && !isKnownType(m.fieldType))
            richWarning(m.fieldInit ? m.fieldInit->line : 0, 0, 0, "",
                    "Unknown type '" + m.fieldType + "' for field '" + m.fieldName + "'");
        if (m.fieldInit) analyseExpr(m.fieldInit.get());
        return;
    }

    if (m.kind == ClassMember::Kind::Property && m.property) {
        auto& prop = *m.property;
        if (prop.hasGet && !prop.autoGet) {
            ctx_.inStaticMethod = m.isStatic;
            string prevFunc2 = ctx_.currentFunc, prevRet2 = ctx_.currentReturnType;
            ctx_.currentFunc = className + "::get_" + prop.name;
            ctx_.currentReturnType = prop.typeName;
            sym_.push();
            if (!m.isStatic) sym_.declare({SymKind::Variable, "this", className, false, false, 0});
            sym_.declare({SymKind::Variable, prop.backingField, prop.typeName, false, false, 0});
            for (auto& s : prop.getBody) analyseStmt(s.get());
            sym_.pop();
            ctx_.currentFunc = prevFunc2; ctx_.currentReturnType = prevRet2;
        }
        if (prop.hasSet && !prop.autoSet) {
            ctx_.inStaticMethod = m.isStatic;
            string prevFunc2 = ctx_.currentFunc, prevRet2 = ctx_.currentReturnType;
            ctx_.currentFunc = className + "::set_" + prop.name;
            ctx_.currentReturnType = "void";
            sym_.push();
            if (!m.isStatic) sym_.declare({SymKind::Variable, "this", className, false, false, 0});
            sym_.declare({SymKind::Variable, "value", prop.typeName, false, false, 0});
            sym_.declare({SymKind::Variable, prop.backingField, prop.typeName, false, false, 0});
            for (auto& s : prop.setBody) analyseStmt(s.get());
            sym_.pop();
            ctx_.currentFunc = prevFunc2; ctx_.currentReturnType = prevRet2;
        }
        ctx_.inStaticMethod = prevStatic;
        return;
    }

    if (m.kind == ClassMember::Kind::Method && m.method) {
        if (m.isOverride && m.isAbstract) {
            ctx_.inStaticMethod = m.isStatic;
            ctx_.inStaticMethod = prevStatic;
            return;
        }
        if (m.isOverride) checkOverride(m.method->name, m.method->line);
        else              checkNoOverride(m.method->name, m.method->line);

        if (m.isAbstract && !m.method->body.empty())
            richError(m.method->line, 0, 0, "E0404", "Abstract method '" + m.method->name + "' must not have a body");
        if (m.method->isNative && !m.method->body.empty())
            richError(m.method->line, 0, 0, "E0901", "Native method '" + m.method->name + "' must not have a body");

        ctx_.inStaticMethod = m.isStatic;
        checkAttributes(m.attrs, m.method->line, m.isStatic, false);

        if (m.isAbstract || m.method->isNative) { ctx_.inStaticMethod = prevStatic; return; }

        string prevFunc       = ctx_.currentFunc;
        string prevReturnType = ctx_.currentReturnType;
        ctx_.currentFunc       = className + "::" + m.method->name;
        ctx_.currentReturnType = m.method->returnType;
        bool prevAsync = ctx_.inAsync, prevGen = ctx_.inGenerator;
        ctx_.inAsync = m.method->isAsync; ctx_.inGenerator = m.method->isGenerator;
        bool resumable = m.method->isAsync || m.method->isGenerator;
        if (m.method->isAsync && m.method->isGenerator)
            richError(m.method->line, 0, 0, "GS0304", "Method '" + m.method->name + "' cannot be both async and an iterator (it contains 'yield')");
        else if (m.method->isAsync && m.method->returnType != "Task")
            richError(m.method->line, 0, 0, "GS0301", "An async method must return 'Task' or 'Task<T>', not '" + m.method->returnType + "'",
                      "Task", m.method->returnType, "Change the return type to Task (no result) or Task<T> (a result of type T).");
        else if (m.method->isGenerator && m.method->returnType != "IEnumerator")
            richError(m.method->line, 0, 0, "GS0305", "A method containing 'yield' must return 'IEnumerator', not '" + m.method->returnType + "'",
                      "IEnumerator", m.method->returnType, "Declare it as: public IEnumerator Name() { ... yield return ...; }");
        if (resumable) ctx_.currentReturnType = "";            // `return x;` is checked against T by analyseReturn
        ctx_.asyncResultArgs = m.method->isAsync ? m.method->returnTypeArgs.size() : 0;
        vector<string> prevMethodTP = ctx_.currentMethodTypeParams;
        ctx_.currentMethodTypeParams = m.method->typeParams;

        sym_.push();
        if (!m.isStatic)
            sym_.declare({SymKind::Variable, "this", className, false, false, m.method->line});
        for (auto& p : m.method->params)
            sym_.declare({SymKind::Variable, p.name, p.typeAnnot, p.isConst, false, m.method->line});
        for (auto& s : m.method->body) analyseStmt(s.get());
        if (!resumable && !m.method->returnType.empty() && m.method->returnType != "void") {
            if (!blockAlwaysReturns(m.method->body))
                richError(m.method->line, 0, 0, "E0303", "Method '" + className + "::" + m.method->name
                    + "' has return type '" + m.method->returnType
                    + "' but doesn't return a value on all paths.",
                    "", "", "Add a return statement covering every path (e.g. an 'else' branch, or a trailing return).");
        }
        sym_.pop();

        ctx_.currentMethodTypeParams = prevMethodTP;
        ctx_.currentFunc       = prevFunc;
        ctx_.currentReturnType = prevReturnType;
        ctx_.inAsync = prevAsync; ctx_.inGenerator = prevGen;
        ctx_.inStaticMethod    = prevStatic;
        return;
    }

    if (m.kind == ClassMember::Kind::AsmMethod && m.asmMethod) {
        if (!ctx_.currentClassIsUnsafe)
            richError(0, 0, 0, "E0802", "@asm decorator is not allowed outside of an @Unsafe class.");
        checkAttributes(m.attrs, 0, m.isStatic, true);

        auto& am = *m.asmMethod;
        if (!am.strInsns.empty() && !am.hexInsns.empty())
            richError(0, 0, 0, "", "Asm method '" + am.name + "': cannot mix string and hex instructions");

        for (auto& rp : am.regParams) {
            if (rp.reg.empty())
                richError(0, 0, 0, "", "Asm method '" + am.name + "': empty register name");
        }
        ctx_.inStaticMethod = prevStatic;
        return;
    }
}

inline void SemanticAnalyser::checkOverride(const string& methodName, int line) {
    if (ctx_.currentClass.empty()) return;
    if (!ancestorHasMethod(ctx_.currentClass, methodName))
        richError(line, 0, 0, "E0403", "Method signature mismatch in override: '" + methodName
                   + "' does not override any method in a base class of '" + ctx_.currentClass + "'");
}

inline void SemanticAnalyser::checkNoOverride(const string& methodName, int line) {
    if (ctx_.currentClass.empty()) return;
    if (ancestorHasMethod(ctx_.currentClass, methodName))
        richError(line, 0, 0, "E0401", "Method '" + methodName + "' shadows virtual method in base class.",
                  "", "", "Use the 'override' keyword.");
}

inline void SemanticAnalyser::analyseExtension(const ExtensionStmt* ext) {
    if (!isPrimitiveType(ext->targetType) && !ctx_.structFields.count(ext->targetType))
        richWarning(ext->line, 0, 0, "", "Extension on unknown type '" + ext->targetType + "'");

    for (auto& m : ext->methods) {
        if (m.kind != ClassMember::Kind::Method || !m.method) continue;
        sym_.push();
        for (auto& p : m.method->params) {
            sym_.declare({SymKind::Variable, p.name, p.typeAnnot, p.isConst, false, m.method->line});
        }
        string prevFunc       = ctx_.currentFunc;
        string prevReturnType = ctx_.currentReturnType;
        ctx_.currentFunc       = "__ext_" + ext->targetType + "__" + m.method->name;
        ctx_.currentReturnType = m.method->returnType;
        for (auto& s : m.method->body) analyseStmt(s.get());
        if (!m.method->returnType.empty() && m.method->returnType != "void") {
            if (!blockAlwaysReturns(m.method->body))
                richError(m.method->line, 0, 0, "E0303", "Extension method '" + m.method->name
                    + "' has return type '" + m.method->returnType
                    + "' but doesn't return a value on all paths.",
                    "", "", "Add a return statement covering every path (e.g. an 'else' branch, or a trailing return).");
        }
        ctx_.currentFunc       = prevFunc;
        ctx_.currentReturnType = prevReturnType;
        sym_.pop();
    }
}

inline void SemanticAnalyser::analyseStruct(const StructDeclStmt* s) {
    unordered_set<string> seen;
    for (auto& f : s->fields) {
        if (seen.count(f.name))
            richError(s->line, 0, 0, "", "Duplicate field '" + f.name + "' in struct '" + s->name + "'");
        seen.insert(f.name);
        if (!isKnownType(f.typeName))
            richWarning(s->line, 0, 0, "", "Unknown type '" + f.typeName + "' for field '" + f.name + "'");
    }
}

inline void SemanticAnalyser::analyseVarDecl(const VarStmt* s) {
    if (sym_.inScope(s->name) && s->name != "_")
        richWarning(s->line, 0, 0, "", "Variable '" + s->name + "' shadows an outer declaration");

    string initType;
    if (s->init && !dynamic_cast<const NullExpr*>(s->init.get()))
        initType = analyseExpr(s->init.get());
    if (initType == "void")
        richError(s->line, s->init->col, 1, "GS0216", "A method that returns void has no value to store in '" + s->name + "'", "a value", "void");
    if (ctx_.structClasses.count(s->typeAnnot) && s->hasInit && dynamic_cast<const NullExpr*>(s->init.get()))
        richError(s->line, s->col, (int)s->typeAnnot.size(), "GS0214", "'" + s->typeAnnot + "' is a struct: it is a value and can never be null",
                  "", "null", "Write  " + s->typeAnnot + " " + s->name + "{};  for the zero value.");

    bool newOfSameType = false;
    if (auto* ne = dynamic_cast<const NewExpr*>(s->init.get())) newOfSameType = (ne->typeName == s->typeAnnot);
    if (!s->typeAnnot.empty() && !isKnownType(s->typeAnnot) && !newOfSameType)
        richError(s->line, s->col, (int)s->typeAnnot.size(), "GS0107", "Type not found " + s->typeAnnot);

    bool isListLiteralInit = (s->typeAnnot == "List") && dynamic_cast<const ArrLitExpr*>(s->init.get());

    if (!s->typeAnnot.empty() && !initType.empty() && !isListLiteralInit)
        if (!typesCompatible(s->typeAnnot, initType)) {
            int col = s->init ? s->init->col : 0;
            int spanLen = 0;
            if (auto* se = dynamic_cast<const StrExpr*>(s->init.get())) spanLen = (int)se->v.size() + 2;
            richError(s->line, col, spanLen, "GS0201", "Type mismatch",
                      s->typeAnnot, initType,
                      "Convert the value to " + s->typeAnnot + " or change the variable type.");
        }

    string varType = s->typeAnnot.empty() ? initType : s->typeAnnot;
    vector<string> varTypeArgs = s->typeArgs;
    const NewExpr* initNew = dynamic_cast<const NewExpr*>(s->init.get());
    vector<string> initArgs = initNew ? initNew->typeArgs : (s->init ? typeArgsOfNow(s->init.get()) : vector<string>{});
    string initArgsType = initNew ? initNew->typeName : initType;
    if (!varTypeArgs.empty()) {
        auto tpIt = ctx_.classTypeParams.find(s->typeAnnot);
        size_t want = tpIt != ctx_.classTypeParams.end() ? tpIt->second.size() : 0;
        if (want == 0 && tpIt != ctx_.classTypeParams.end() && !isBuiltinGenericType(s->typeAnnot)) {   // only classes declared in this file; imported ones may be erased aliases
            richError(s->line, s->col, (int)s->typeAnnot.size(), "GS0104", "Type '" + s->typeAnnot + "' is not generic",
                      "", "", "Remove the type arguments <" + varTypeArgs[0] + ">.");
            varTypeArgs.clear();
        } else if (want && varTypeArgs.size() != want) {
            richError(s->line, s->col, (int)s->typeAnnot.size(), "GS0104",
                      "Wrong number of type arguments for '" + s->typeAnnot + "'",
                      to_string(want), to_string(varTypeArgs.size()));
            varTypeArgs.clear();
        } else {
            for (auto& ta : varTypeArgs)
                if (!isKnownType(ta)) {
                    richError(s->line, s->col + (int)s->typeAnnot.size() + 1, (int)ta.size(), "GS0107", "Type not found " + ta);
                    varTypeArgs.clear();
                    break;
                }
        }
        if (!varTypeArgs.empty() && !initArgs.empty() && initArgsType == s->typeAnnot
            && initArgs != varTypeArgs) {
            auto join = [](const string& b, const vector<string>& a) {
                string r = b + "<"; for (size_t i = 0; i < a.size(); ++i) r += (i ? ", " : "") + a[i]; return r + ">";
            };
            richError(s->line, s->init->col, 3, "GS0201", "Type mismatch",
                      join(s->typeAnnot, varTypeArgs), join(initArgsType, initArgs),
                      "The declared type arguments and the assigned value's type arguments must match.");
        }
    } else if (s->typeAnnot.empty() && !initArgs.empty()) {
        varTypeArgs = initArgs;   // var b = new Box<int>();  /  var b = Make();
    } else if (s->typeAnnot.empty() == false && varTypeArgs.empty() && !initArgs.empty() && initArgsType == s->typeAnnot) {
        varTypeArgs = initArgs;   // Box b = new Box<int>();  (keep the information)
    }
    sym_.declare({SymKind::Variable, s->name, varType, s->isConst, false, s->line, varTypeArgs});
}

inline void SemanticAnalyser::analyseIf(const IfStmt* s) {
    analyseExpr(s->cond.get());
    analyseStmt(s->then_.get());
    if (s->else_) analyseStmt(s->else_.get());
}

inline void SemanticAnalyser::analyseWhile(const WhileStmt* s) {
    analyseExpr(s->cond.get());
    bool prev = ctx_.inLoop; ctx_.inLoop = true;
    analyseStmt(s->body.get());
    ctx_.inLoop = prev;
}

inline void SemanticAnalyser::analyseFor(const ForStmt* s) {
    sym_.push();
    if (s->init) analyseStmt(s->init.get());
    if (s->cond) analyseExpr(s->cond.get());
    if (s->incr) analyseExpr(s->incr.get());
    bool prev = ctx_.inLoop; ctx_.inLoop = true;
    analyseStmt(s->body.get());
    ctx_.inLoop = prev;
    sym_.pop();
}

inline void SemanticAnalyser::analyseReturn(const ReturnStmt* s) {
    if (ctx_.inFallbackBlock) {
        string t;
        if (s->val) t = analyseExpr(s->val.get());
        if (!ctx_.fallbackSawReturn) {
            ctx_.fallbackReturnType = t;
            ctx_.fallbackReturnLine = s->line;
            ctx_.fallbackSawReturn  = true;
        } else if (!t.empty() && !ctx_.fallbackReturnType.empty() && !typesCompatible(ctx_.fallbackReturnType, t)) {
            richError(s->line, 0, 0, "GS0211", "Type mismatch",
                      ctx_.fallbackReturnType, t,
                      "Every 'return' in a '?.' fallback block must produce the same type.");
        }
        return;
    }
    if (ctx_.currentFunc.empty())
        richError(s->line, 0, 0, "", "'return' outside of function");

    string retType;
    if (s->val) retType = analyseExpr(s->val.get());
    if (ctx_.inAsync) {
        if (s->val && ctx_.asyncResultArgs == 0)
            richError(s->line, 0, 0, "GS0302", "This async method returns 'Task' (no result), so 'return' cannot carry a value",
                      "", "", "Declare the method as Task<T> to return a value.");
        else if (!s->val && ctx_.asyncResultArgs > 0)
            richError(s->line, 0, 0, "GS0302", "This async method returns 'Task<T>', so 'return' must carry a value");
        return;
    }
    if (ctx_.inGenerator) {
        richError(s->line, 0, 0, "GS0306", "'return' is not allowed in an iterator method", "", "", "Use 'yield break;' to stop the iteration.");
        return;
    }

    if (!ctx_.currentReturnType.empty() && ctx_.currentReturnType != "void") {
        if (!retType.empty() && !typesCompatible(ctx_.currentReturnType, retType))
            richError(s->line, 0, 0, "", "Return type mismatch in '" + ctx_.currentFunc + "'",
                      ctx_.currentReturnType, retType);
    }
}

inline void SemanticAnalyser::analyseBlock(const BlockStmt* s) {
    sym_.push();
    for (size_t i = 0; i < s->body.size(); ++i) {
        analyseStmt(s->body[i].get());
        if (i + 1 < s->body.size() && stmtAlwaysReturns(s->body[i].get()))
            richWarning(s->body[i + 1]->line, 0, 0, "", "Unreachable code");
    }
    sym_.pop();
}

inline void SemanticAnalyser::analyseAsmStmt(const AsmStmt* s) {
    if (!ctx_.currentClassIsUnsafe)
        richError(s->line, 0, 0, "E0801", "unsafe _asm_ block is not allowed outside of an @Unsafe class.",
                  "", "", "Move this code into a method of a class marked @Unsafe.");

    if (s->hexInsns.empty() && s->strInsns.empty() && s->regBinds.empty())
        richWarning(s->line, 0, 0, "", "Empty unsafe _asm_ block");

    bool prevUnsafe = ctx_.inUnsafe; ctx_.inUnsafe = true;
    for (auto& rb : s->regBinds) {
        if (rb.reg.empty()) richError(s->line, 0, 0, "", "Empty register name in _asm_ binding");
        if (rb.val) analyseExpr(rb.val.get());
    }
    ctx_.inUnsafe = prevUnsafe;
}

inline void SemanticAnalyser::analyseTryCatch(const TryCatchStmt* s) {
    analyseStmt(s->tryBlock.get());
    for (auto& c : s->catches) {
        sym_.push();
        if (!c.var.empty())
            sym_.declare({SymKind::Variable, c.var, c.type.empty() ? "Exception" : c.type,
                          false, false, c.line});
        if (c.block) analyseStmt(c.block.get());
        sym_.pop();
    }
    if (s->finallyBlock) analyseStmt(s->finallyBlock.get());
}

inline void SemanticAnalyser::analyseThrow(const ThrowStmt* s) {
    if (s->val) analyseExpr(s->val.get());
}

inline void SemanticAnalyser::analyseExprStmt(const ExprStmt* s) {
    analyseExpr(s->expr.get());
}

inline string SemanticAnalyser::analyseExpr(const Expr* e) {
    if (!e) return "";

    if (auto* x = dynamic_cast<const NumExpr*>(e)) {
        return x->isFloatLiteral ? "float" : ((x->v == (int64_t)x->v) ? "int" : "float");
    }
    if (dynamic_cast<const StrExpr*>(e) || dynamic_cast<const RawStrExpr*>(e))
        return "String";
    if (dynamic_cast<const BoolExpr*>(e))   return "bool";
    if (dynamic_cast<const NullExpr*>(e))   return "null";
    if (dynamic_cast<const NullptrExpr*>(e))return "null";
    if (dynamic_cast<const CStringExpr*>(e))return "cstring";

    if (auto* x = dynamic_cast<const VarExpr*>(e)) {
        auto* sym = sym_.lookup(x->name);
        bool isImplicitMember = !ctx_.currentClass.empty() && classChainHasMember(ctx_.currentClass, x->name);
        bool inStaticClass = !ctx_.currentClass.empty() && ctx_.classIsStaticClass.count(ctx_.currentClass)
                              && ctx_.classIsStaticClass[ctx_.currentClass];
        if (!sym && isImplicitMember && classChainHasField(ctx_.currentClass, x->name) && !inStaticClass
            && !classChainHasStaticField(ctx_.currentClass, x->name)) {
            // Bare instance-field access (`count` == `this.count`) is allowed in
            // instance methods; in a static method there is no `this`.
            if (ctx_.inStaticMethod)
                richError(x->line, x->col, (int)x->name.size(), "E0107",
                          "Instance field '" + x->name + "' cannot be accessed from a static method",
                          "", "", "Use an instance (obj." + x->name + ") or make the field static.");
        }
        static const unordered_set<string> builtinNamespaces = {"System", "String", "Math", "IO", "GC"};
        if (!sym && !isImplicitMember && !ctx_.knownFunctions.count(x->name)
            && !ctx_.knownEnums.count(x->name) && !ctx_.importedClassNames.count(x->name)
            && !builtinNamespaces.count(x->name)
            && x->name != "value")
            richError(x->line, x->col, (int)x->name.size(), "GS0101",
                      "Name not found",
                      "", "", "'" + x->name + "' is not declared in this scope. "
                      "Check for a typo, or declare it before use.");
        if (ctx_.importedClassNames.count(x->name)) return x->name;
        return sym ? sym->typeName : "";
    }
    if (auto* x = dynamic_cast<const AwaitExpr*>(e)) {
        if (!ctx_.inAsync)
            richError(x->line, x->col, 5, "GS0303", "'await' can only be used inside an async method",
                      "", "", "Mark the enclosing method 'async' and declare it to return Task or Task<T>.");
        analyseExpr(x->operand.get());
        return "";
    }
    if (dynamic_cast<const ThisExpr*>(e)) {
        if (ctx_.currentClass.empty())
            richError(e->line, 0, 0, "", "'this' used outside of a class method");
        if (ctx_.inStaticMethod)
            richError(e->line, 0, 0, "", "'this' used in a static method");
        return ctx_.currentClass;
    }
    if (auto* x = dynamic_cast<const TernaryExpr*>(e))   return analyseTernary(x);
    if (auto* x = dynamic_cast<const NullCoalesceExpr*>(e)) return analyseNullCoalesce(x);
    if (auto* x = dynamic_cast<const BinaryExpr*>(e))    return analyseBinary(x);
    if (auto* x = dynamic_cast<const AssignExpr*>(e))    return analyseAssign(x);
    if (auto* x = dynamic_cast<const CallExpr*>(e))      return analyseCall(x);
    if (auto* x = dynamic_cast<const FieldExpr*>(e))     return analyseField(x);
    if (auto* x = dynamic_cast<const NamespacedExpr*>(e))return analyseNamespaced(x);

    if (auto* x = dynamic_cast<const UnaryExpr*>(e)) {
        string t = analyseExpr(x->right.get());
        if (x->op == TT::Bang) return "bool";
        return t;
    }
    if (auto* x = dynamic_cast<const PostfixExpr*>(e)) {
        return analyseExpr(x->target.get());
    }
    if (auto* x = dynamic_cast<const IndexExpr*>(e)) {
        string arrType = analyseExpr(x->arr.get());
        string it = analyseExpr(x->idx.get());
        bool looksLikeArray = arrType == "array"
            || (arrType.size() >= 2 && arrType.compare(arrType.size() - 2, 2, "[]") == 0);
        if (looksLikeArray && !it.empty() && it != "auto" && !isNumericType(it))
            richError(x->line, 0, 0, "", "Array index must be numeric, got '" + it + "'");
        return "";
    }
    if (auto* x = dynamic_cast<const ArrLitExpr*>(e)) {
        for (auto& el : x->elems) analyseExpr(el.get());
        return "array";
    }
    if (auto* x = dynamic_cast<const TupleLitExpr*>(e)) {
        for (auto& el : x->elems) analyseExpr(el.get());
        return "Tuple";
    }
    if (auto* x = dynamic_cast<const DictLitExpr*>(e)) {
        for (auto& k : x->keys) analyseExpr(k.get());
        for (auto& v : x->values) analyseExpr(v.get());
        return "Dictionary";
    }
    if (auto* x = dynamic_cast<const NewExpr*>(e)) {
        if (ctx_.structClasses.count(x->typeName))
            richError(x->line, x->col, (int)x->typeName.size(), "GS0213", "'" + x->typeName + "' is a struct, a value type: 'new' is not allowed",
                      "", "new " + x->typeName,
                      "Write " + x->typeName + "{...} or declare it directly:  " + x->typeName + " v{};");
        static const unordered_set<string> builtinExcTypes = {
            "Exception", "ArithmeticException", "DivisionByZeroException",
            "NullReferenceException", "IndexOutOfBoundsException",
            "NativeMethodNotFoundException", "InvalidCastException", "AssertionError", "NumberFormatException"
        };
        if (!ctx_.classMembers.count(x->typeName) && !ctx_.structFields.count(x->typeName)
            && !builtinExcTypes.count(x->typeName))
            richError(x->line, x->col > 0 ? x->col + 4 : 0, (int)x->typeName.size(), "GS0107", "Type not found " + x->typeName);
        auto absIt = ctx_.classIsAbstract.find(x->typeName);
        if (absIt != ctx_.classIsAbstract.end() && absIt->second)
            richError(x->line, 0, 0, "E0102", "Cannot instantiate abstract class '" + x->typeName + "'");
        auto tpIt = ctx_.classTypeParams.find(x->typeName);
        if (tpIt != ctx_.classTypeParams.end() && !tpIt->second.empty()) {
            if (!x->typeArgs.empty() && x->typeArgs.size() != tpIt->second.size())
                richError(x->line, 0, 0, "E0602", "Wrong number of type arguments for '" + x->typeName + "'",
                          to_string(tpIt->second.size()), to_string(x->typeArgs.size()));
        }
        for (auto& a : x->args) analyseExpr(a.get());
        return x->typeName;
    }
    if (auto* x = dynamic_cast<const StructLitExpr*>(e)) {
        if (!ctx_.structFields.count(x->typeName) && !ctx_.classMembers.count(x->typeName))
            richWarning(x->line, 0, 0, "", "Struct literal: unknown type '" + x->typeName + "'");
        for (auto& v : x->values) analyseExpr(v.get());
        return x->typeName;
    }
    if (auto* x = dynamic_cast<const CastExpr*>(e)) {
        analyseExpr(x->operand.get()); return x->targetType;
    }
    if (auto* x = dynamic_cast<const AngleCastExpr*>(e)) {
        analyseExpr(x->operand.get()); return x->targetType;
    }
    if (auto* x = dynamic_cast<const IntrinsicExpr*>(e)) {
        for (auto& a : x->args) analyseExpr(a.get()); return "";
    }
    if (auto* x = dynamic_cast<const AddrOfExpr*>(e)) {
        analyseExpr(x->operand.get()); return "pointer";
    }
    if (auto* x = dynamic_cast<const DerefExpr*>(e)) {
        analyseExpr(x->operand.get()); return "";
    }
    if (auto* x = dynamic_cast<const NullAssertExpr*>(e)) {
        return analyseExpr(x->operand.get());
    }
    if (auto* x = dynamic_cast<const AsExpr*>(e)) {
        analyseExpr(x->operand.get());
        return x->targetType;
    }
    if (auto* x = dynamic_cast<const SizeofExpr*>(e)) {
        return "uint64";
    }
    if (auto* x = dynamic_cast<const ThrowExpr*>(e)) {
        analyseExpr(x->value.get()); return "null";
    }
    return "";
}

inline string SemanticAnalyser::analyseTernary(const TernaryExpr* e) {
    analyseExpr(e->cond.get());
    string thenT = analyseExpr(e->thenExpr.get());
    string elseT = analyseExpr(e->elseExpr.get());
    if (!thenT.empty() && !elseT.empty() && !typesCompatible(thenT, elseT))
        richWarning(e->line, 0, 0, "", "Ternary branches have different types", thenT, elseT);
    return thenT.empty() ? elseT : thenT;
}

inline string SemanticAnalyser::analyseNullCoalesce(const NullCoalesceExpr* e) {
    string chainType = analyseExpr(e->chain.get());
    string fallbackType;
    if (e->fallbackIsBlock) {
        bool   prevIn   = ctx_.inFallbackBlock;
        string prevType = ctx_.fallbackReturnType;
        int    prevLine = ctx_.fallbackReturnLine;
        bool   prevSaw  = ctx_.fallbackSawReturn;
        ctx_.inFallbackBlock   = true;
        ctx_.fallbackReturnType = "";
        ctx_.fallbackReturnLine = e->line;
        ctx_.fallbackSawReturn  = false;

        sym_.push();
        for (size_t i = 0; i < e->fallbackBlock.size(); ++i)
            analyseStmt(e->fallbackBlock[i].get());
        sym_.pop();

        fallbackType = ctx_.fallbackReturnType;

        ctx_.inFallbackBlock   = prevIn;
        ctx_.fallbackReturnType = prevType;
        ctx_.fallbackReturnLine = prevLine;
        ctx_.fallbackSawReturn  = prevSaw;
    } else {
        fallbackType = analyseExpr(e->fallbackExpr.get());
    }
    if (!chainType.empty() && !fallbackType.empty() && !typesCompatible(chainType, fallbackType))
        richError(e->line, 0, 0, "GS0210", "Type mismatch",
                  chainType, fallbackType,
                  "The ':' fallback value must match the type produced by the '?.' expression.");
    return chainType.empty() ? fallbackType : chainType;
}

inline string SemanticAnalyser::analyseBinary(const BinaryExpr* e) {
    string lt = analyseExpr(e->l.get());
    string rt = analyseExpr(e->r.get());
    switch (e->op) {
        case TT::EqEq: case TT::BangEq: case TT::Lt: case TT::Le:
        case TT::Gt:   case TT::Ge:     case TT::AndAnd: case TT::OrOr:
        case TT::KwIn:
            return "bool";
        case TT::Plus:
            if (lt == "String" || rt == "String") return "String";
            return lt.empty() ? rt : lt;
        default:
            return lt.empty() ? rt : lt;
    }
}

inline string SemanticAnalyser::analyseAssign(const AssignExpr* e) {
    string targetT = analyseExpr(e->target.get());
    string valT    = analyseExpr(e->val.get());

    if (auto* ve = dynamic_cast<const VarExpr*>(e->target.get())) {
        auto* sym = sym_.lookup(ve->name);
        if (sym && sym->isConst)
            richError(e->line, 0, 0, "", "Assignment to const variable '" + ve->name + "'");
    }

    if (auto* fe = dynamic_cast<const FieldExpr*>(e->target.get())) {
        bool isThis = dynamic_cast<const ThisExpr*>(fe->obj.get()) != nullptr;
        string ownerType = isThis ? ctx_.currentClass : analyseExpr(fe->obj.get());
        if (!ownerType.empty()) {
            auto rit = ctx_.classReadonlyFields.find(ownerType);
            if (rit != ctx_.classReadonlyFields.end() && rit->second.count(fe->field)) {
                bool inOwnCtor = isThis && ctx_.currentFunc == (ownerType + "::<ctor>");
                if (!inOwnCtor)
                    richError(e->line, 0, 0, "E0601", "Cannot assign to readonly field '" + fe->field
                              + "' outside of its declaring class's constructor.", "", "",
                              "readonly fields may only be assigned once, inside a constructor of '"
                              + ownerType + "', via 'this." + fe->field + "'.");
            }
        }
    }

    if (!targetT.empty() && !valT.empty() && !typesCompatible(targetT, valT))
        richWarning(e->line, 0, 0, "", "Possible type mismatch in assignment", targetT, valT);
    return targetT;
}

inline string SemanticAnalyser::analyseCall(const CallExpr* e) {
    if (auto* ns = dynamic_cast<const NamespacedExpr*>(e->callee.get())) {
        analyseNamespaced(ns);
        for (auto& a : e->args) analyseExpr(a.get());
        return "";
    }
    if (auto* fe = dynamic_cast<const FieldExpr*>(e->callee.get())) {
        analyseField(fe);
        string objType = lastFieldObjType_;
        vector<string> recvArgsV = lastObjTypeArgs_;
        const vector<string>* recvArgs = recvArgsV.empty() ? nullptr : &recvArgsV;
        vector<string> argTypes;
        for (auto& a : e->args) argTypes.push_back(analyseExpr(a.get()));
        return checkMethodCall(e, objType, fe->field, argTypes, recvArgs);
    }
    if (auto* ve = dynamic_cast<const VarExpr*>(e->callee.get())) {
        auto* sym = sym_.lookup(ve->name);
        bool isImplicitSelfCall = !ctx_.currentClass.empty() && classChainHasMember(ctx_.currentClass, ve->name);
        if (!sym && !isImplicitSelfCall && !ctx_.knownFunctions.count(ve->name) && !ctx_.hasWildcardUse)
            richError(e->line, e->col, (int)ve->name.size(), "GS0102", "Call to undeclared function '" + ve->name + "'",
                      "", "", isSysBuiltin(ve->name)
                          ? "Add 'import System;' to use '" + ve->name + "' without the 'System::' prefix."
                          : "'" + ve->name + "' is not a function, local variable, or method of the current class "
                            "(or of an imported package). Check for a typo, or add the missing 'import'.");
        else if (!sym) {
            auto ait = ctx_.functionArity.find(ve->name);
            if (ait != ctx_.functionArity.end()) {
                int n = (int)e->args.size();
                if (n < ait->second.first || n > ait->second.second)
                    richError(e->line, 0, (int)ve->name.size(), "GS0103",
                              "Wrong number of arguments to '" + ve->name + "'",
                              ait->second.first == ait->second.second ? to_string(ait->second.first)
                                  : (to_string(ait->second.first) + ".." + to_string(ait->second.second)),
                              to_string(n));
            }
        }
        vector<string> argTypes;
        for (auto& a : e->args) argTypes.push_back(analyseExpr(a.get()));
        if (sym) {
            auto dit = ctx_.delegateReturnType.find(sym->typeName);
            if (dit != ctx_.delegateReturnType.end()) return dit->second;
        }
        if (!sym && isImplicitSelfCall) {
            string r = checkMethodCall(e, ctx_.currentClass, ve->name, argTypes);
            if (!r.empty()) return r;
        }
        return sym ? sym->typeName : "";
    }
    analyseExpr(e->callee.get());
    for (auto& a : e->args) analyseExpr(a.get());
    return "";
}

inline string SemanticAnalyser::checkMethodCall(const CallExpr* e, const string& cls, const string& mname,
                                                const vector<string>& argTypes, const vector<string>* recvArgs) {
    if (cls.empty()) return "";
    const FuncStmt* fn = nullptr;
    unordered_set<string> seen;
    size_t minAr = SIZE_MAX, maxAr = 0;      // arities of the overloads named mname (for the error below)
    for (string cur = cls; !cur.empty() && !seen.count(cur) && !fn; ) {
        seen.insert(cur);
        auto cit = ctx_.classMethodSigs.find(cur);
        if (cit != ctx_.classMethodSigs.end()) {
            auto mit = cit->second.find(mname);
            if (mit != cit->second.end()) {
                for (auto* f : mit->second) {
                    size_t mn = 0;
                    for (auto& p : f->params) if (!p.defaultExpr) ++mn;
                    minAr = min(minAr, mn); maxAr = max(maxAr, f->params.size());
                    if (e->args.size() >= mn && e->args.size() <= f->params.size()) { fn = f; break; }
                }
            }
        }
        auto bIt = ctx_.classBase.find(cur);
        cur = (bIt != ctx_.classBase.end()) ? bIt->second : "";
    }
    if (!fn && minAr != SIZE_MAX) {          // the method exists, but no overload takes this many arguments
        size_t n = e->args.size();
        richError(e->line, e->col, (int)mname.size(), "GS0103", "Wrong number of arguments to '" + mname + "'",
                  minAr == maxAr ? to_string(minAr) : to_string(minAr) + ".." + to_string(maxAr), to_string(n),
                  n < minAr ? "Pass the missing argument(s) to '" + mname + "'." : "Remove the extra argument(s); '" + mname + "' takes at most " + to_string(maxAr) + ".");
        return "";
    }
    if (!fn && minAr == SIZE_MAX) {          // no method of that name at all: only claimed for fully known classes
        auto cm = ctx_.classMembers.find(cls);
        static const unordered_set<string> objectBuiltins = {"ToString","Equals","HashCode","GetClassName","GetType","ReferenceEquals"};
        if (cls == "Object" || cls == "String") return "";                  // builtin classes with natively implemented members
        bool ext = false;
        for (string cur = cls; !cur.empty() && !ext; ) {
            auto xe = ctx_.extensionMethods.find(cur);
            if (xe != ctx_.extensionMethods.end() && find(xe->second.begin(), xe->second.end(), mname) != xe->second.end()) ext = true;
            auto bIt = ctx_.classBase.find(cur); cur = bIt != ctx_.classBase.end() ? bIt->second : "";
        }
        if (cm != ctx_.classMembers.end() && !classChainHasMember(cls, mname) && !objectBuiltins.count(mname) && !ext
            && !isGenericClass(cls) && !ctx_.structFields.count(cls) && !ctx_.hasWildcardUse)
            richError(e->line, e->col, (int)mname.size(), "GS0108", "Class '" + cls + "' has no method '" + mname + "'",
                      "", mname, "Check the spelling, or declare '" + mname + "' in " + cls + ".");
        return "";
    }
    if (!fn) return "";
    const auto& tps = fn->typeParams;
    // Class-level type parameters bound by the receiver's declared type (Box<int> b; b.Set(...)).
    unordered_map<string, string> classBind;
    vector<string> classTps;
    {
        auto ctp = ctx_.classTypeParams.find(cls);
        if (ctp != ctx_.classTypeParams.end()) {
            classTps = ctp->second;
            if (recvArgs && recvArgs->size() == classTps.size() && ctx_.classMethodSigs[cls].count(mname))
                for (size_t i = 0; i < classTps.size(); ++i) classBind[classTps[i]] = (*recvArgs)[i];
        }
    }
    int tl = e->typeArgLine ? e->typeArgLine : e->line, tc = e->typeArgCol;
    if (!e->typeArgs.empty() && tps.empty()) {
        richError(tl, tc, 1, "GS0104", "Method '" + mname + "' is not generic", "", "",
                  "Remove the type arguments <" + e->typeArgs[0] + ">; '" + mname + "' declares no type parameters.");
        return "";
    }
    if (tps.empty() && classBind.empty()) {
        // plain method: arguments of clearly different kinds (number / String / bool) are rejected
        auto kind = [&](const string& t) -> int {
            if (t == "int" || t == "int8" || t == "int16" || t == "int32" || t == "int64" || t == "uint" || t == "uint8" || t == "uint16" || t == "uint32" || t == "uint64"
                || t == "long" || t == "short" || t == "byte" || t == "float" || t == "float32" || t == "double") return 1;
            if (t == "String" || t == "string") return 2;
            if (t == "bool" || t == "boolean") return 3;
            return 0;
        };
        if (!isGenericClass(cls))
            for (size_t i = 0; i < e->args.size(); ++i) {
                size_t pi = i;                                                   // named argument: match the parameter by name
                if (i < e->argNames.size() && !e->argNames[i].empty()) {
                    pi = fn->params.size();
                    for (size_t j = 0; j < fn->params.size(); ++j) if (fn->params[j].name == e->argNames[i]) pi = j;
                }
                if (pi >= fn->params.size()) continue;
                int kp = kind(fn->params[pi].typeAnnot), ka = kind(argTypes[i]);
                if (kp && ka && kp != ka)
                    richError(e->args[i]->line, e->args[i]->col, 1, "GS0105", "Argument " + to_string(i + 1) + " of '" + mname + "' has the wrong type",
                              fn->params[pi].typeAnnot, argTypes[i], "Convert the value to " + fn->params[pi].typeAnnot + ".");
            }
        retArgsFor_ = e; retTypeArgs_ = fn->returnTypeArgs;
        if (fn->returnType == "void") return "void";
        return fn->returnTypeArgs.empty() ? "" : fn->returnType;
    }

    unordered_map<string, string> bind = classBind;
    if (!e->typeArgs.empty()) {
        if (e->typeArgs.size() != tps.size()) {
            richError(tl, tc, 1, "GS0104", "Wrong number of type arguments for '" + mname + "'",
                      to_string(tps.size()), to_string(e->typeArgs.size()));
            return "";
        }
        for (size_t i = 0; i < tps.size(); ++i) {
            if (!isKnownType(e->typeArgs[i])) {
                int off = 1;
                for (size_t k = 0; k < i; ++k) off += (int)e->typeArgs[k].size() + 2;
                richError(tl, tc + off, (int)e->typeArgs[i].size(), "GS0107", "Type not found " + e->typeArgs[i]);
                return "";
            }
            bind[tps[i]] = e->typeArgs[i];
        }
    }
    auto splitSuffix = [](const string& t, string& suffix) {
        string b = t; suffix.clear();
        while (true) {
            if (b.size() > 2 && b.compare(b.size() - 2, 2, "[]") == 0) { suffix = "[]" + suffix; b.resize(b.size() - 2); }
            else if (!b.empty() && b.back() == '*' && b.size() > 1)   { suffix = "*" + suffix;  b.pop_back(); }
            else break;
        }
        return b;
    };
    auto isTP = [&](const string& t) {
        for (auto& tp : tps) if (tp == t) return true;
        for (auto& tp : classTps) if (tp == t && !classBind.count(tp)) return true;
        return false;
    };
    auto subst = [&](const string& t) {
        string suf; string b = splitSuffix(t, suf);
        auto it = bind.find(b);
        return it != bind.end() ? it->second + suf : t;
    };
    // No explicit type arguments: infer each T from the first argument that uses it.
    for (size_t i = 0; i < e->args.size() && i < fn->params.size(); ++i) {
        string suf, b = splitSuffix(fn->params[i].typeAnnot, suf);
        if (!isTP(b) || bind.count(b)) continue;
        string at = argTypes[i];
        if (at.empty() || at == "null" || at == "auto") continue;
        string asuf, ab = splitSuffix(at, asuf);
        if (suf.empty()) bind[b] = at;
        else if (asuf == suf) bind[b] = ab;
    }
    auto spanOf = [](const Expr* x) -> int {
        if (auto* s = dynamic_cast<const StrExpr*>(x)) return (int)s->v.size() + 2;
        if (auto* v = dynamic_cast<const VarExpr*>(x)) return (int)v->name.size();
        if (auto* b = dynamic_cast<const BoolExpr*>(x)) return b->v ? 4 : 5;
        return 1;
    };
    for (size_t i = 0; i < e->args.size() && i < fn->params.size(); ++i) {
        string expected = subst(fn->params[i].typeAnnot);
        string got = argTypes[i];
        if (got.empty() || expected.empty()) continue;
        string suf; if (isTP(splitSuffix(expected, suf))) continue;
        if (!typesCompatible(expected, got)) {
            string what = e->typeArgs.empty()
                ? (classBind.count(fn->params[i].typeAnnot)
                       ? "'" + cls + "<" + (*recvArgs)[0] + (recvArgs->size() > 1 ? ", ..." : "") + ">' fixes '"
                         + fn->params[i].typeAnnot + "' to " + expected + "."
                       : "Type parameter '" + fn->params[i].typeAnnot + "' was inferred from an earlier argument.")
                : "'" + mname + "<" + e->typeArgs[0] + (e->typeArgs.size() > 1 ? ", ..." : "")
                  + ">' fixes parameter '" + fn->params[i].name + "' to type " + expected + ".";
            richError(e->args[i]->line, e->args[i]->col, spanOf(e->args[i].get()), "GS0105",
                      "Argument " + to_string(i + 1) + " of '" + mname + "' has the wrong type",
                      expected, got, what);
        }
    }
    retArgsFor_ = e; retTypeArgs_.clear();
    for (auto& a : fn->returnTypeArgs) retTypeArgs_.push_back(subst(a));
    string ret = subst(fn->returnType);
    string suf;
    if (isTP(splitSuffix(ret, suf))) return "";
    return ret;
}

inline vector<string> SemanticAnalyser::typeArgsOfNow(const Expr* x) {
    if (auto* v = dynamic_cast<const VarExpr*>(x)) {
        if (const Symbol* sy = sym_.lookup(v->name)) return sy->typeArgs;
        unordered_set<string> seen;
        for (string cur = ctx_.currentClass; !cur.empty() && !seen.count(cur); ) {
            seen.insert(cur);
            auto it = ctx_.classFieldTypeArgs.find(cur);
            if (it != ctx_.classFieldTypeArgs.end()) { auto f = it->second.find(v->name); if (f != it->second.end()) return f->second; }
            auto b = ctx_.classBase.find(cur); cur = b != ctx_.classBase.end() ? b->second : "";
        }
        return {};
    }
    if (x == retArgsFor_) return retTypeArgs_;
    if (x == fieldArgsFor_) return fieldResultArgs_;
    return {};
}

inline string SemanticAnalyser::analyseField(const FieldExpr* e) {
    string objType = analyseExpr(e->obj.get());
    if (objType.empty())   // unqualified field of the current class used as receiver: box.Set(..)
        if (auto* ov = dynamic_cast<const VarExpr*>(e->obj.get()))
            if (!sym_.lookup(ov->name)) {
                unordered_set<string> seen0;
                for (string cur = ctx_.currentClass; !cur.empty() && !seen0.count(cur); ) {
                    seen0.insert(cur);
                    auto it = ctx_.classMembers.find(cur);
                    if (it != ctx_.classMembers.end() && it->second.count(ov->name)) {
                        auto fa = ctx_.classFieldTypeArgs.find(cur);
                        if (fa != ctx_.classFieldTypeArgs.end() && fa->second.count(ov->name)) objType = it->second[ov->name];
                        break;
                    }
                    auto b = ctx_.classBase.find(cur); cur = b != ctx_.classBase.end() ? b->second : "";
                }
            }
    // ENGINE PATCH: `Vector3.Up * 2.0f` - a static property / constant of a STRUCT, read through the type name. The receiver
    // is a type, not a value (objType is empty), so the member's declared type was never looked up and the whole
    // expression was typed as the number on its right ("Type mismatch: expected Vector3, found float").
    if (objType.empty())
        if (auto* tv = dynamic_cast<const VarExpr*>(e->obj.get()))
            if (!sym_.lookup(tv->name) && ctx_.structClasses.count(tv->name)) {
                auto mit = ctx_.classMembers.find(tv->name);
                if (mit != ctx_.classMembers.end()) {
                    auto f = mit->second.find(e->field);
                    if (f != mit->second.end()) { lastFieldObjType_ = tv->name; lastObjTypeArgs_.clear(); return f->second; }
                }
            }
    lastFieldObjType_ = objType;
    lastObjTypeArgs_ = typeArgsOfNow(e->obj.get());
    vector<string> recvArgs = lastObjTypeArgs_;
    fieldArgsFor_ = nullptr;
    string fieldResult;
    if (!objType.empty()) {
        // generic field access: Box<int> a; a.item -> int ; holder.box -> Box<int> args
        unordered_set<string> seen;
        for (string cur = objType; !cur.empty() && !seen.count(cur); ) {
            seen.insert(cur);
            auto mit = ctx_.classMembers.find(cur);
            if (mit != ctx_.classMembers.end()) {
                auto f = mit->second.find(e->field);
                if (f != mit->second.end()) {
                    auto tps = ctx_.classTypeParams.find(cur);
                    string ft = f->second;
                    if (cur == objType && tps != ctx_.classTypeParams.end() && !tps->second.empty()
                        && recvArgs.size() == tps->second.size()) {
                        string suf = ft; string base = ft;
                        while (base.size() > 2 && base.compare(base.size()-2, 2, "[]") == 0) base.resize(base.size()-2);
                        suf = ft.substr(base.size());
                        for (size_t i = 0; i < tps->second.size(); ++i)
                            if (tps->second[i] == base) { fieldResult = recvArgs[i] + suf; break; }
                    }
                    // ENGINE PATCH: a member whose declared type is a STRUCT is typed as that struct (`transform.Position * 2.0f`,
                    // `Vector3.Up * s`). Plain fields otherwise stay untyped here, and an untyped left operand made the whole
                    // expression take the type of the number on its right ("Type mismatch: expected Vector3, found float").
                    if (fieldResult.empty() && ctx_.structClasses.count(ft)) fieldResult = ft;
                    auto fa = ctx_.classFieldTypeArgs.find(cur);
                    if (fa != ctx_.classFieldTypeArgs.end() && fa->second.count(e->field)) {
                        fieldResultArgs_ = fa->second[e->field];
                        if (cur == objType && tps != ctx_.classTypeParams.end() && recvArgs.size() == tps->second.size())
                            for (auto& a : fieldResultArgs_)
                                for (size_t i = 0; i < tps->second.size(); ++i) if (tps->second[i] == a) { a = recvArgs[i]; break; }
                        fieldArgsFor_ = e;
                        if (fieldResult.empty()) fieldResult = ft;   // generic-typed field: Box<int> f -> Box
                    }
                    break;
                }
            }
            auto b = ctx_.classBase.find(cur); cur = b != ctx_.classBase.end() ? b->second : "";
        }
    }
    if (!objType.empty()) {
        auto cit = ctx_.classMembers.find(objType);
        if (cit != ctx_.classMembers.end() && !classChainHasMember(objType, e->field)) {
            auto sit = ctx_.structFields.find(objType);
            bool isStructField = sit != ctx_.structFields.end()
                && find(sit->second.begin(), sit->second.end(), e->field) != sit->second.end();
            bool isBuiltinExcMessage = false;
            if (!isStructField && e->field == "Message") {
                static const unordered_set<string> builtinExcTypes = {
                    "Exception", "ArithmeticException", "DivisionByZeroException",
                    "NullReferenceException", "IndexOutOfBoundsException",
                    "NativeMethodNotFoundException", "InvalidCastException", "AssertionError", "NumberFormatException"
                };
                unordered_set<string> seen;
                for (string cur = objType; !cur.empty() && !seen.count(cur); ) {
                    seen.insert(cur);
                    if (builtinExcTypes.count(cur)) { isBuiltinExcMessage = true; break; }
                    auto bIt = ctx_.classBase.find(cur);
                    cur = (bIt != ctx_.classBase.end()) ? bIt->second : "";
                }
            }
            if (!isStructField && !isBuiltinExcMessage) {
                richWarning(e->line, 0, 0, "", "Type '" + objType + "' has no member '" + e->field + "'");
            }
        } else if (cit != ctx_.classMembers.end()) {
            string owner = findPrivateFieldOwner(objType, e->field);
            if (!owner.empty() && ctx_.currentClass != owner) {
                richError(e->line, 0, 0, "E0107",
                    "Field '" + e->field + "' of class '" + owner + "' is private",
                    "'" + e->field + "' is declared without 'public' in '" + owner
                    + "', so it can only be accessed from " + owner + "'s own methods.");
            }
        }
    }
    lastObjTypeArgs_ = recvArgs;
    return fieldResult;
}

inline string SemanticAnalyser::analyseNamespaced(const NamespacedExpr* e) {
    string realNs = ctx_.namespaceAliases.count(e->ns) ? ctx_.namespaceAliases[e->ns] : e->ns;
    string key = realNs + "::" + e->member;
    auto* sym = sym_.lookup(key);
    if (sym) return sym->typeName;

    auto cit = ctx_.classMembers.find(realNs);
    if (cit != ctx_.classMembers.end()) {
        auto mit = cit->second.find(e->member);
        if (mit != cit->second.end()) return mit->second;
        if (classChainHasMember(realNs, e->member)) return "";
    }

    if (realNs == "System" || realNs == "String" || realNs == "Math"
        || realNs == "IO"   || realNs == "GC")
        return "";

    if (ctx_.namespaceAliases.count(e->ns)) return "";

    richWarning(e->line, 0, 0, "", "Unknown namespaced name '" + realNs + "::" + e->member + "'");
    return "";
}

inline bool SemanticAnalyser::isNumericType(const string& t) const {
    static const unordered_set<string> nums = {
        "int","int8","int16","int32","int64","long",
        "uint","uint8","uint16","uint32","uint64",
        "float","float32","float64","double","char","number",
        "byte","short"
    };
    return nums.count(t) > 0;
}

inline bool SemanticAnalyser::isPrimitiveType(const string& t) const {
    if (t == "String") return true;
    return isNumericType(t) || t == "bool" || t == "boolean" || t == "cstring"
        || t == "void" || t == "array" || t == "auto";
}

inline bool SemanticAnalyser::isKnownType(const string& t) const {
    if (isPrimitiveType(t)) return true;
    if (t == "Object" || t == "object") return true;
    if (ctx_.knownEnums.count(t)) return true;
    if (ctx_.knownDelegates.count(t)) return true;
    for (auto& tp : ctx_.currentMethodTypeParams) if (tp == t) return true;
    if (!ctx_.currentClass.empty()) {
        auto tpIt = ctx_.classTypeParams.find(ctx_.currentClass);
        if (tpIt != ctx_.classTypeParams.end()) {
            for (auto& tp : tpIt->second) if (tp == t) return true;
        }
    }
    static const unordered_set<string> builtinExcTypes = {
        "Exception", "ArithmeticException", "DivisionByZeroException",
        "NullReferenceException", "IndexOutOfBoundsException",
        "NativeMethodNotFoundException", "InvalidCastException", "AssertionError", "NumberFormatException"
    };
    if (builtinExcTypes.count(t)) return true;
    if (ctx_.classMembers.count(t)) return true;
    if (ctx_.structFields.count(t)) return true;
    if (ctx_.ifaceMethods.count(t)) return true;
    if (!t.empty() && t.back() == '*') return true;
    if (t.size() >= 2 && t.compare(t.size()-2, 2, "[]") == 0)
        return isKnownType(t.substr(0, t.size()-2));
    return false;
}

inline bool SemanticAnalyser::classIsA(const string& sub, const string& super) const {
    if (super.empty() || sub == super) return true;
    if (super == "Object" || super == "object") return true;
    string cur = sub;
    unordered_set<string> seen;
    while (!cur.empty() && !seen.count(cur)) {
        seen.insert(cur);
        auto ifIt = ctx_.classInterfaces.find(cur);
        if (ifIt != ctx_.classInterfaces.end())
            for (auto& iface : ifIt->second)
                if (iface == super || classIsA(iface, super)) return true;
        auto bIt = ctx_.classBase.find(cur);
        string next = (bIt != ctx_.classBase.end()) ? bIt->second : "";
        if (next.empty() && cur != "Object" && ctx_.classMembers.count(cur)) next = "Object";
        if (next == super) return true;
        cur = next;
    }
    return false;
}

inline bool SemanticAnalyser::typesCompatible(const string& a, const string& b) const {
    if (a.empty() || b.empty()) return true;
    if (a == "auto" || b == "auto") return true;
    if (a == b) return true;
    if (b == "null" && (a.back() == '*' || a == "pointer")) return true;
    if (isNumericType(a) && isNumericType(b)) return true;
    if ((a == "bool" || a == "boolean") && (b == "bool" || b == "boolean")) return true;
    if ((a == "String" || a == "cstring") && (b == "String" || b == "cstring")) return true;
    bool aArr = a == "array" || (a.size() >= 2 && a.compare(a.size()-2, 2, "[]") == 0);
    bool bArr = b == "array" || (b.size() >= 2 && b.compare(b.size()-2, 2, "[]") == 0);
    if (aArr && bArr) return true;
    if (b == "null" && (ctx_.classMembers.count(a) || ctx_.ifaceMethods.count(a) || a == "Object")) return true;
    if ((ctx_.classMembers.count(b) || ctx_.classMembers.count(a) || ctx_.ifaceMethods.count(a))
        && classIsA(b, a)) return true;
    return false;
}

inline bool SemanticAnalyser::stmtAlwaysReturns(const Stmt* s) const {
    if (dynamic_cast<const ReturnStmt*>(s))  return true;
    if (dynamic_cast<const ThrowStmt*>(s))   return true;
    if (dynamic_cast<const BreakStmt*>(s))   return true;
    if (auto* b = dynamic_cast<const BlockStmt*>(s))
        return blockAlwaysReturns(b->body);
    if (auto* i = dynamic_cast<const IfStmt*>(s))
        return i->else_ && stmtAlwaysReturns(i->then_.get()) && stmtAlwaysReturns(i->else_.get());
    if (auto* w = dynamic_cast<const WhileStmt*>(s)) {
        if (auto* b = dynamic_cast<const BoolExpr*>(w->cond.get()))
            return b->v;
        return false;
    }
    if (auto* t = dynamic_cast<const TryCatchStmt*>(s)) {
        // A `finally` that itself always returns/throws makes the whole
        // try/catch definite regardless of try/catch (it runs no matter
        // what). Otherwise it's definite only if the try body AND every
        // catch clause are each definite on their own.
        if (t->finallyBlock && stmtAlwaysReturns(t->finallyBlock.get())) return true;
        if (!t->tryBlock || !stmtAlwaysReturns(t->tryBlock.get())) return false;
        for (auto& c : t->catches)
            if (!c.block || !stmtAlwaysReturns(c.block.get())) return false;
        return true;
    }
    return false;
}

inline bool SemanticAnalyser::blockAlwaysReturns(const vector<unique_ptr<Stmt>>& body) const {
    for (auto& s : body) if (stmtAlwaysReturns(s.get())) return true;
    return false;
}

