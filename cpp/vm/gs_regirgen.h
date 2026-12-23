
#pragma once
#include "gs_regir.h"
#include "gs_regbytecode.h"
#include "gs_regopt.h"
#include "gs_ast.h"
#include "gs_lexer.h"
#include "gs_parser.h"
#include "gs_sema.h"
#include "gs_packages.h"
#include "gs_vfs.h"
#include <stdexcept>
#include <fstream>
#include <sstream>
#include <set>
#include <algorithm>
#include <tuple>
#include <sys/stat.h>
#include <dirent.h>

class RegIRGen {
public:
    void setModuleSearchDir(const string& dir) { moduleSearchDir_ = dir; }

    void setProjectRoot(const string& dir) { projectRoot_ = dir; }

    void setSourceFileName(const string& baseName) { sourceBaseName_ = baseName; }

    void setOptLevel(int level) { optLevel_ = level; }

    RProgBC compile(const vector<unique_ptr<Stmt>>& program) {
        for (auto& name : {"Exception", "ArithmeticException", "DivisionByZeroException",
                            "NullReferenceException", "IndexOutOfBoundsException", "NumberFormatException"}) {
            ClassInfo info;
            info.classRef = mangleNamespaceClass("", name);
            classes_[name] = move(info);
        }

        bool compilingObjectItself = false;
        for (auto& s : program)
            if (auto* c = dynamic_cast<const ClassDeclStmt*>(s.get()))
                if (c->name == "Object") { compilingObjectItself = true; break; }
        if (!compilingObjectItself) {
            loadAndLinkOptional("lang.Object", 0);
        }

        // A file's own package is implicitly imported: every class in the same package is
        // visible without writing `import <ownpackage>;` (an explicit self-import is harmless).
        ownClassNames_.clear();
        string ownPackage;
        // ENGINE PATCH: packages DECLARED IN THIS SAME SOURCE (`package A; ... package B; import A; ...`) are already part of the
        // unit: importing one needs no folder and loads nothing. The engine compiles all its scripts as one unit made of such
        // sections (a game's classes refer to each other in cycles, which one-file-at-a-time package loading cannot do).
        unordered_set<string> unitPackages;
        for (auto& s : program) {
            if (auto* c = dynamic_cast<const ClassDeclStmt*>(s.get())) ownClassNames_.insert(c->name);
            else if (auto* pk = dynamic_cast<const PackageStmt*>(s.get())) { ownPackage = pk->name; unitPackages.insert(pk->name); }
        }
        if (!ownPackage.empty() && !unitPackages.count(ownPackage)) {
            bool alreadyImported = false;
            for (auto& s : program)
                if (auto* u = dynamic_cast<const ImportStmt*>(s.get())) if (u->ns == ownPackage) alreadyImported = true;
            if (!alreadyImported) {
                loadAndLinkModuleOptional(ownPackage, 0);
            }
        }
        for (auto& s : program)
            if (auto* u = dynamic_cast<const ImportStmt*>(s.get())) {
                if (unitPackages.count(u->ns)) { if (u->ns == "System") importSystem_ = true; continue; }
                if (u->ns == ownPackage) {
                    // Self-import is implicit anyway; sibling load problems only matter if a sibling is used.
                    loadAndLinkModuleOptional(u->ns, u->line);
                } else
                loadAndLinkModule(u->ns, u->line);
                if (u->ns == "System") importSystem_ = true;
            } else if (auto* uw = dynamic_cast<const UseWildcardStmt*>(s.get())) {
                wildcardUsedAliases_.insert(uw->alias);
            }
        for (auto& s : program) {
            if (auto* iface = dynamic_cast<const InterfaceDeclStmt*>(s.get())) {
                ifaceNames_.insert(iface->name);
                ifaceBaseInterfaces_[iface->name] = iface->baseInterfaces;
            }
        }
        {
            unordered_set<string> visitedInterfaceScanFiles;
            for (auto& s : program)
                if (auto* u = dynamic_cast<const ImportStmt*>(s.get()))
                    { if (!unitPackages.count(u->ns)) scanInterfacesFromPackage(u->ns, visitedInterfaceScanFiles); }
        }
        for (auto& s : program) collectSignatures(s.get());
        for (auto& s : program) collectInlineCandidates(s.get());
        for (auto& s : program) compileTopLevel(s.get());
        if (!sourceBaseName_.empty()) {
            auto expectedIt = classes_.find(sourceBaseName_);
            bool expectedHasMain = false;
            if (expectedIt != classes_.end()) {
                auto mit = expectedIt->second.methodMap.find("Main");
                if (mit != expectedIt->second.methodMap.end()
                    && expectedIt->second.methodIsStatic.count("Main")
                    && expectedIt->second.methodIsStatic.at("Main")) {
                    mainMethodRef_ = mit->second;
                    expectedHasMain = true;
                }
            }
            if (!expectedHasMain) {
                for (auto& [clsName, info] : classes_) {
                    auto mit = info.methodMap.find("Main");
                    if (mit != info.methodMap.end()
                        && info.methodIsStatic.count("Main") && info.methodIsStatic.at("Main")) {
                        throw runtime_error("RegIRGen: class '" + clsName
                            + "' has a 'Main' entry method but does not match this source file's name ('"
                            + sourceBaseName_ + ".gs') — rename the class to '" + sourceBaseName_
                            + "', or rename the file to '" + clsName + ".gs'");
                    }
                }
            }
        } else {
            auto pit = classes_.find("Program");
            if (pit != classes_.end()) {
                auto mit = pit->second.methodMap.find("Main");
                if (mit != pit->second.methodMap.end()) mainMethodRef_ = mit->second;
            }
        }
        prog_.entryPointMethodRef = mainMethodRef_;

        if (!pendingStaticInits_.empty()) {
            RFuncBC sfn;
            sfn.name = "$staticInit()V";
            beginFunction(sfn);
            for (auto& p : pendingStaticInits_) {
                curClassName_ = p.className;
                curClassIsStatic_ = true;
                uint16_t r = compileExpr(p.initExpr);
                emit({ROp::StSFld, 0, r, 0, 0, 0, cpFieldRef(p.classRef, p.fieldName, p.typeDesc)});
            }
            curClassName_.clear();
            curClassIsStatic_ = false;
            endFunction();
            sfn.tableEntry.methodRef = sfn.name;
            sfn.tableEntry.name = "$staticInit";
            sfn.tableEntry.ownerClass = "";
            sfn.tableEntry.flags = MethodFlags::Public | MethodFlags::Static;
            sfn.tableEntry.maxRegisters = sfn.maxRegisters;
            sfn.tableEntry.maxArguments = sfn.maxArguments;
            prog_.functions.push_back(move(sfn));
        }

        return move(prog_);
    }

private:
    RProgBC prog_;
    string  mainMethodRef_;
    string  sourceBaseName_;
    unordered_set<string> ownClassNames_;   // classes declared by the file being compiled

    struct PendingStaticInit { string classRef, className, fieldName, typeDesc; const Expr* initExpr; };
    vector<PendingStaticInit> pendingStaticInits_;

    string moduleSearchDir_ = "./module";
    string projectRoot_ = ".";
    int optLevel_ = 3;
    unordered_set<string> linkedModules_;

    unordered_map<string, const vector<FuncStmt::Param>*> methodParamsByRef_;
    struct InlineCandidate {
        const vector<FuncStmt::Param>* params;
        const Expr* returnExpr;
        bool isStatic;
    };
    unordered_map<string, InlineCandidate> inlineMethods_;
    unordered_set<string> inliningInProgress_;

    static bool callCanTarget(const vector<FuncStmt::Param>& params,
                               const vector<unique_ptr<Expr>>& args,
                               const vector<string>& argNames) {
        vector<bool> filled(params.size(), false);
        size_t nextPositional = 0;
        for (size_t i = 0; i < args.size(); ++i) {
            bool named = i < argNames.size() && !argNames[i].empty();
            if (named) {
                bool found = false;
                for (size_t j = 0; j < params.size(); ++j)
                    if (params[j].name == argNames[i]) {
                        if (filled[j]) return false;
                        filled[j] = true; found = true; break;
                    }
                if (!found) return false;
            } else {
                while (nextPositional < params.size() && filled[nextPositional]) nextPositional++;
                if (nextPositional >= params.size()) return false;
                filled[nextPositional] = true; nextPositional++;
            }
        }
        for (size_t j = 0; j < params.size(); ++j)
            if (!filled[j] && !params[j].defaultExpr) return false;
        return true;
    }

    vector<uint16_t> resolveCallArgRegs(const vector<unique_ptr<Expr>>& args,
                                         const vector<string>& argNames,
                                         const vector<FuncStmt::Param>& params) {
        vector<const Expr*> slot(params.size(), nullptr);
        vector<bool> filled(params.size(), false);
        size_t nextPositional = 0;
        for (size_t i = 0; i < args.size(); ++i) {
            bool named = i < argNames.size() && !argNames[i].empty();
            if (named) {
                bool found = false;
                for (size_t j = 0; j < params.size(); ++j) {
                    if (params[j].name == argNames[i]) {
                        if (filled[j])
                            throw runtime_error("RegIRGen: argument '" + argNames[i] + "' specified more than once");
                        slot[j] = args[i].get(); filled[j] = true; found = true;
                        break;
                    }
                }
                if (!found)
                    throw runtime_error("RegIRGen: no parameter named '" + argNames[i] + "' on this call target");
            } else {
                while (nextPositional < params.size() && filled[nextPositional]) nextPositional++;
                if (nextPositional >= params.size())
                    throw runtime_error("RegIRGen: too many positional arguments in this call");
                slot[nextPositional] = args[i].get(); filled[nextPositional] = true;
                nextPositional++;
            }
        }
        vector<uint16_t> regs;
        for (size_t j = 0; j < params.size(); ++j) {
            if (filled[j]) regs.push_back(compileValue(slot[j]));
            else if (params[j].defaultExpr) regs.push_back(compileExpr(params[j].defaultExpr.get()));
            else throw runtime_error("RegIRGen: missing required argument '" + params[j].name + "'");
        }
        return regs;
    }

    bool importSystem_ = false;

    unordered_map<string, string> classAliases_;
    unordered_set<string> wildcardUsedAliases_;

    string resolveClassAlias(const string& name) const {
        auto it = classAliases_.find(name);
        return it != classAliases_.end() ? it->second : name;
    }

    static const unordered_set<string>& systemBuiltinNames() {
        static const unordered_set<string> names = {
            "TimeMilli","TimeNano","Sleep","Print","Println","Input","Exit",
            "GetEnv","Argc","Argv","MemAlloc","MemFree","MemCopy","MemSet",
        };
        return names;
    }

    const Expr* substituteNode_ = nullptr;
    uint16_t    substituteReg_  = 0;

    struct FallbackCtx { uint16_t resultReg; string endLabel; };
    vector<FallbackCtx> fallbackCtxStack_;

    static bool fileExists(const string& path) { return gsvfs::exists(path); }

    string classNameFromTypeDescriptor(const string& desc) {
        if (desc.empty() || desc[0] != 'C') return "";
        return classSimpleNameFromRef(desc);
    }

    string classSimpleNameFromRef(const string& classRef) {
        string s = classRef;
        if (!s.empty() && s.front() == 'C') s.erase(0, 1);
        if (!s.empty() && s.back() == ';') s.pop_back();
        auto pos = s.find_last_of('/');
        return pos == string::npos ? s : s.substr(pos + 1);
    }

    static string methodNameFromMethodRef(const string& ref) {
        auto sep = ref.find("::");
        if (sep == string::npos) return ref;
        auto paren = ref.find('(', sep);
        return ref.substr(sep + 2, (paren == string::npos ? ref.size() : paren) - sep - 2);
    }

    static vector<string> splitArgDescriptors(const string& s) {
        vector<string> out;
        size_t i = 0;
        while (i < s.size()) {
            size_t start = i;
            if (s[i] == 'C') { while (i < s.size() && s[i] != ';') i++; if (i < s.size()) i++; }
            else if (s[i] == '[') {
                i++;
                if (i < s.size() && s[i] == 'C') { while (i < s.size() && s[i] != ';') i++; if (i < s.size()) i++; }
                else if (i < s.size()) i++;
            }
            else if (s[i] == 'K') { i = s.size(); }
            else { i++; }
            out.push_back(s.substr(start, i - start));
        }
        return out;
    }

    static int argCountFromMethodRef(const string& ref) {
        auto lp = ref.find('(');
        auto rp = ref.find(')', lp);
        if (lp == string::npos || rp == string::npos) return 0;
        return (int)splitArgDescriptors(ref.substr(lp + 1, rp - lp - 1)).size();
    }

    static string joinFromPathNamespace(const string& fromPath, const string& className) {
        string p = fromPath;
        while (p.rfind("./", 0) == 0) p = p.substr(2);
        while (!p.empty() && p.back() == '/') p.pop_back();
        for (auto& c : p) if (c == '/') c = '.';
        return p.empty() ? className : (p + "." + className);
    }

    void scanInterfacesFromPackage(const string& ns, unordered_set<string>& visited) {
        bool dirExists = false;
        for (auto& c : listPackageClasses(ns, dirExists)) scanInterfacesFromUsing(ns + "." + c, visited);
        if (!projectRoot_.empty())
            for (auto& e : gspkg::filesOf(projectRoot_, moduleSearchDir_, ns)) scanInterfacesFromUsing(e.module, visited);   // `package ns;` files in other folders
    }

    void scanInterfacesFromUsing(const string& ns, unordered_set<string>& visited) {
        string relPath = ns;
        for (auto& c : relPath) if (c == '.') c = '/';
        string path;
        string projSrcPath = projectRoot_ + "/" + relPath + ".gs";
        string sysSrcPath = moduleSearchDir_ + "/" + relPath + ".gs";
        if (fileExists(projSrcPath)) path = projSrcPath;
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
                    ifaceNames_.insert(iface->name);
                    ifaceBaseInterfaces_[iface->name] = iface->baseInterfaces;
                } else if (auto* u = dynamic_cast<const ImportStmt*>(s.get())) {
                    scanInterfacesFromPackage(u->ns, visited);
                }
            }
        } catch (...) {  }
    }

    // Is `ns` (e.g. "System.String") a single class/file module?
    bool isFileModule(const string& ns) const {
        string rel = ns;
        for (auto& c : rel) if (c == '.') c = '/';
        return fileExists(moduleSearchDir_ + "/" + rel + ".gsrc")
            || fileExists(projectRoot_ + "/" + rel + ".gsrc")
            || fileExists(projectRoot_ + "/" + rel + ".gs");
    }

    // Class names (file base names) that make up the package `ns` (a folder):
    // compiled .gsrc files in the module dir, plus .gsrc/.gs files in the project dir.
    vector<string> listPackageClasses(const string& ns, bool& dirExists) const {
        string rel = ns;
        for (auto& c : rel) if (c == '.') c = '/';
        vector<string> out;
        unordered_set<string> seen;
        dirExists = false;
        auto scan = [&](const string& dir, bool allowSource) {
            std::vector<std::pair<string, bool>> ents;
            if (!gsvfs::listDir(dir, ents)) return;
            dirExists = true;
            for (auto& en : ents) {
                string f = en.first;
                string base;
                if (f.size() > 5 && f.substr(f.size() - 5) == ".gsrc") base = f.substr(0, f.size() - 5);
                else if (allowSource && f.size() > 3 && f.substr(f.size() - 3) == ".gs") base = f.substr(0, f.size() - 3);
                if (!base.empty() && seen.insert(base).second) out.push_back(base);
            }
        };
        scan(moduleSearchDir_ + "/" + rel, true);
        scan(projectRoot_ + "/" + rel, true);
        std::sort(out.begin(), out.end());
        return out;
    }

    // "Load it if it is there" helpers for the IMPLICIT imports (lang.Object, the file's own package). (ENGINE PATCH,
    // vm_patches/engine_no_exceptions_on_normal_compile.patch.) Their callers used to call loadAndLinkOne/Module and swallow the
    // exception thrown when the module does not exist - which is the normal case in an embedded host, so every compile threw
    // and caught a C++ exception. Exception unwinding is not reliable on every device (an Android 11 tablet crashed inside
    // libc++'s unwinder), so we check first and only call the throwing loader when there is something to load.
    bool moduleSourceExists(const string& ns) const {
        string rel = ns;
        for (auto& c : rel) if (c == '.') c = '/';
        return fileExists(moduleSearchDir_ + "/" + rel + ".gsrc") || fileExists(projectRoot_ + "/" + rel + ".gsrc")
            || fileExists(projectRoot_ + "/" + rel + ".gs")       || fileExists(moduleSearchDir_ + "/" + rel + ".gs");
    }
    void loadAndLinkOptional(const string& ns, int line) {
        if (!moduleSourceExists(ns)) { linkedModules_.insert(ns); return; }   // same bookkeeping as a failed load
        try { loadAndLinkOne(ns, line); } catch (const exception&) {}
    }
    void loadAndLinkModuleOptional(const string& ns, int line) {
        bool dirExists = false;
        if (listPackageClasses(ns, dirExists).empty()) {
            // a package declared by `package X;` files in other folders has no folder of its own
            bool any = false;
            if (!projectRoot_.empty()) any = !gspkg::filesOf(projectRoot_, moduleSearchDir_, ns).empty();
            if (!any) return;                                                 // nothing to load (the old code threw and ignored it)
        }
        try { loadAndLinkModule(ns, line); } catch (const exception&) {}
    }

    // `import X;` — import the package (folder) X: every class in it.
    //   * `System` is the built-in package: always allowed, even with no files
    //   * there are no single-file imports: `import X.Y;` where X/Y is a class is an error
    void loadAndLinkModule(const string& ns, int line) {
        bool dirExists = false;
        auto classes = listPackageClasses(ns, dirExists);
        vector<string> declared;                           // modules of files that say `package <ns>;`, in any folder
        if (!projectRoot_.empty())
            for (auto& e : gspkg::filesOf(projectRoot_, moduleSearchDir_, ns))
                if (!ownClassNames_.count(e.cls)) declared.push_back(e.module);
        if (!classes.empty() || !declared.empty()) {
            for (auto& c : classes) {
                if (ownClassNames_.count(c)) continue;   // the file being compiled declares it itself
                loadAndLinkOne(ns + "." + c, line);
            }
            for (auto& m : declared) loadAndLinkOne(m, line);
            return;
        }
        if (ns == "System") return;
        if (dirExists)
            throw runtime_error("RegIRGen: package '" + ns + "' has no compiled .gsrc classes in '"
                                 + moduleSearchDir_ + "/" + ns + "' — compile its .gs files with gsc first, line "
                                 + to_string(line));
        if (isFileModule(ns)) {
            auto dot = ns.find_last_of('.');
            throw runtime_error("RegIRGen: '" + ns + "' is a class, not a package — single-class imports were removed; "
                                 "write 'import " + (dot == string::npos ? ns : ns.substr(0, dot))
                                 + ";' to import the whole package, line " + to_string(line));
        }
        string rel = ns; for (auto& c : rel) if (c == '.') c = '/';
        throw runtime_error("RegIRGen: package '" + ns + "' not found — expected a folder '"
                             + moduleSearchDir_ + "/" + rel + "' or '" + projectRoot_ + "/" + rel
                             + "' containing classes, line " + to_string(line));
    }

    void loadAndLinkOne(const string& ns, int line) {
        if (linkedModules_.count(ns)) return;
        linkedModules_.insert(ns);
        string relPath = ns;
        for (auto& c : relPath) if (c == '.') c = '/';

        string sysPath = moduleSearchDir_ + "/" + relPath + ".gsrc";
        if (fileExists(sysPath)) {
            RProgBC mod = loadModuleBytecode(ns, sysPath, line);
            linkModule(mod, ns);
            linkTransitiveImports(mod, line);
            return;
        }
        string projRcPath = projectRoot_ + "/" + relPath + ".gsrc";
        if (fileExists(projRcPath)) {
            RProgBC mod = loadModuleBytecode(ns, projRcPath, line);
            linkModule(mod, ns);
            linkTransitiveImports(mod, line);
            return;
        }
        string projSrcPath = projectRoot_ + "/" + relPath + ".gs";
        string sysSrcPath = moduleSearchDir_ + "/" + relPath + ".gs";
        if (!fileExists(projSrcPath) && fileExists(sysSrcPath)) projSrcPath = sysSrcPath;
        if (fileExists(projSrcPath)) {
            RProgBC mod = compileProjectModuleOnDemand(ns, projSrcPath, line);
            linkModule(mod, ns);
            linkTransitiveImports(mod, line);
            return;
        }
        throw runtime_error("RegIRGen: module '" + ns + "' not found — expected one of '"
                             + sysPath + "', '" + projRcPath + "', or '" + projSrcPath
                             + "', line " + to_string(line));
    }

    void linkTransitiveImports(const RProgBC& mod, int line) {
        for (auto& dep : mod.importedModules) loadAndLinkOne(dep, line);
    }

    RProgBC loadModuleBytecode(const string& ns, const string& path, int line) {
        try {
            return RegBytecode::load(path);
        } catch (const exception& ex) {
            throw runtime_error("RegIRGen: failed to load module '" + ns + "' from '" + path
                                 + "': " + ex.what());
        }
    }

    RProgBC compileProjectModuleOnDemand(const string& ns, const string& path, int line) {
        std::stringstream ss;
        { string _s;
          if (!gsvfs::readFile(path, _s))
              throw runtime_error("RegIRGen: module '" + ns + "' found at '" + path
                                   + "' but could not be opened, line " + to_string(line));
          ss << _s; }
        // Cycle guard: sibling classes in a package import each other implicitly.
        static unordered_set<string> inProgress;
        static unordered_map<string, RProgBC> compiledCache;   // path -> finished module (avoids exponential rebuilds)
        { auto cit = compiledCache.find(path); if (cit != compiledCache.end()) return cit->second; }
        if (inProgress.count(path)) return RProgBC{};
        inProgress.insert(path);
        struct Guard { unordered_set<string>& s; const string& p; ~Guard() { s.erase(p); } } guard{inProgress, path};
        try {
            Lexer lex(ss.str());
            auto tokens = lex.tokenize();
            Parser parser(tokens);
            auto stmts = parser.parseProgram();
            SemanticAnalyser sema;
            sema.setModuleSearchDir(moduleSearchDir_);
            sema.setProjectRoot(projectRoot_);
            sema.run(stmts);
            RegIRGen nested;
            nested.setModuleSearchDir(moduleSearchDir_);
            nested.setProjectRoot(projectRoot_);
            RProgBC compiled = nested.compile(stmts);
            compiledCache[path] = compiled;
            return compiled;
        } catch (const SemanticError& e) {
            vector<string> srcLines; { std::stringstream ls(ss.str()); string l; while (std::getline(ls, l)) srcLines.push_back(l); }
            string detail;
            for (auto& d : e.diags) detail += d.toRichString(path, srcLines) + "\n";
            throw runtime_error("RegIRGen: semantic analysis failed while compiling module '" + ns
                                 + "' from '" + path + "' (" + to_string(e.diags.size()) + " error(s))\n" + detail);
        } catch (const exception& ex) {
            throw runtime_error("RegIRGen: failed to compile module '" + ns + "' from '" + path
                                 + "': " + string(ex.what()) + ", line " + to_string(line));
        }
    }

    void linkModule(const RProgBC& mod, const string& ns) {
        prog_.importedModules.push_back(ns);
        for (auto& ct : mod.classTable) {
            string simpleName = classSimpleNameFromRef(ct.classRef);
            if (classes_.count(simpleName)) continue;
            ClassInfo info;
            info.classRef = ct.classRef;
            info.baseClassRef = ct.parent;
            info.baseClassName = ct.parent.empty() ? "" : classSimpleNameFromRef(ct.parent);
            for (auto& ite : ct.interfaceSlots)
                info.interfaces.push_back(classSimpleNameFromRef(ite.interfaceClassRef));
            // ENGINE PATCH: a class that arrives from another package (compiled elsewhere) must keep its struct-ness and its
            // field order: without them `Vec v{1,2,3}` on an imported struct failed with "requires 'new'", and imported structs
            // lost copy-on-assign.
            info.isStruct = ct.isValueType;
            if (info.isStruct) anyStruct_ = true;
            for (auto& fte : ct.fields) {
                info.fieldTypeDesc[fte.name] = fte.typeDescriptor;
                info.fieldClassType[fte.name] = classNameFromTypeDescriptor(fte.typeDescriptor);
                info.fieldIsStatic[fte.name] = (fte.flags & (uint32_t)MethodFlags::Static) != 0;
                if (!info.fieldIsStatic[fte.name]) {
                    info.fieldOrder.push_back({fte.name, classNameFromTypeDescriptor(fte.typeDescriptor)});
                    info.fieldIsPublicForLiteral[fte.name] = true;
                }
            }
            unordered_set<string> staticSet(ct.staticMethodRefs.begin(), ct.staticMethodRefs.end());
            for (auto& vm : ct.virtualMethods) {
                string mname = methodNameFromMethodRef(vm);
                if (mname == ".ctor") {
                    info.ctorByArity[argCountFromMethodRef(vm)] = vm;
                } else if (mname.rfind("get_", 0) == 0) {
                    info.propAccessors[mname.substr(4)].first = vm;
                } else if (mname.rfind("set_", 0) == 0) {
                    info.propAccessors[mname.substr(4)].second = vm;
                } else {
                    info.methodMap[mname] = vm;
                    info.methodOverloads[mname][argCountFromMethodRef(vm)] = vm;
                    info.methodIsStatic[mname] = staticSet.count(vm) != 0;
                }
            }
            for (auto& pte : ct.properties) {
                info.propAccessors[pte.name] = {pte.getterMethodRef, pte.setterMethodRef};
                info.propClassType[pte.name] = classNameFromTypeDescriptor(pte.typeDescriptor);
                info.propIsStatic[pte.name] = pte.isStatic;
            }
            string ctorPrefix = ct.classRef + "::.ctor(";
            for (auto& fn : mod.functions) {
                if (fn.name.rfind(ctorPrefix, 0) == 0)
                    info.ctorByArity[argCountFromMethodRef(fn.name)] = fn.name;
            }
            classes_[simpleName] = move(info);
        }
    }

    struct ClassInfo {
        string classRef;
        string baseClassRef;
        string baseClassName;
        bool   isStaticClass{false};
        bool   isNative{false};
        bool   isStruct{false};     // value type
        vector<string> interfaces;
        vector<pair<string,string>> fieldOrder;
        unordered_map<string, bool> fieldIsPublicForLiteral;
        unordered_map<string, string> methodMap;
        unordered_map<string, unordered_map<int, string>> methodOverloads;
        unordered_map<string, bool> methodIsStatic;
        unordered_map<string, string> fieldTypeDesc;
        unordered_map<string, string> fieldClassType;
        unordered_map<string, string> propClassType;     // ENGINE PATCH: property name -> class name of its type (operator dispatch on `obj.Prop * 2.0f`)
        unordered_map<string, bool> fieldIsStatic;
        unordered_map<string, pair<string,string>> propAccessors;
        unordered_map<string, bool> propIsStatic;
        unordered_map<int, string> ctorByArity;
    };
    unordered_map<string, ClassInfo> classes_;

    unordered_set<string> ifaceNames_;
    unordered_map<string, vector<string>> ifaceBaseInterfaces_;

    bool ifaceIsOrExtends(const string& ifaceName, const string& target, unordered_set<string>& visiting) {
        if (ifaceName == target) return true;
        if (visiting.count(ifaceName)) return false;
        visiting.insert(ifaceName);
        auto it = ifaceBaseInterfaces_.find(ifaceName);
        if (it == ifaceBaseInterfaces_.end()) return false;
        for (auto& b : it->second) if (ifaceIsOrExtends(b, target, visiting)) return true;
        return false;
    }

    bool classImplementsInterface(const string& className, const string& targetIface) {
        unordered_set<string> seenClasses;
        for (string cur = className; !cur.empty() && !seenClasses.count(cur); ) {
            seenClasses.insert(cur);
            auto cit = classes_.find(cur);
            if (cit == classes_.end()) break;
            for (auto& iface : cit->second.interfaces) {
                unordered_set<string> visiting;
                if (ifaceIsOrExtends(iface, targetIface, visiting)) return true;
            }
            cur = cit->second.baseClassName;
        }
        return false;
    }

    struct ResolvedOverload { string ref; const vector<FuncStmt::Param>* params{nullptr}; bool exact{false}; };
    ResolvedOverload resolveOverload(const ClassInfo& info, const string& name,
                                      const vector<unique_ptr<Expr>>& args,
                                      const vector<string>& argNames) {
        ResolvedOverload out;
        auto movIt = info.methodOverloads.find(name);
        if (movIt == info.methodOverloads.end() || movIt->second.empty()) return out;
        auto& overloads = movIt->second;
        bool hasNamed = false;
        for (auto& n : argNames) if (!n.empty()) hasNamed = true;
        auto ait = overloads.find((int)args.size());
        if (!hasNamed && ait != overloads.end()) {
            out.ref = ait->second; out.exact = true;
            auto pit = methodParamsByRef_.find(out.ref);
            if (pit != methodParamsByRef_.end()) out.params = pit->second;
            return out;
        }
        for (auto& kv : overloads) {
            auto pit = methodParamsByRef_.find(kv.second);
            if (pit == methodParamsByRef_.end()) continue;
            if (callCanTarget(*pit->second, args, argNames)) {
                out.ref = kv.second; out.params = pit->second; out.exact = true; return out;
            }
        }
        out.ref = overloads.begin()->second;
        auto pit = methodParamsByRef_.find(out.ref);
        if (pit != methodParamsByRef_.end()) out.params = pit->second;
        return out;
    }

    unordered_map<string, vector<pair<string,string>>> structFields_;

    unordered_map<string, unordered_map<string,int64_t>> enums_;
    unordered_map<string, unordered_set<string>> nativeEnums_;
    string curClassName_;
    bool   curClassIsStatic_{false};

    RFuncBC*         curFn_{nullptr};
    uint16_t         nextReg_{0};
    vector<unordered_map<string, uint16_t>> scopes_;

    unordered_map<string, string> varClassType_;

    vector<std::tuple<string,string,string,string>> pendingExcRegions_;
    struct LoopCtx { vector<size_t> breakPatches, continuePatches; string continueLabel; };
    vector<LoopCtx>  loopStack_;
    unordered_map<string, size_t> labelDefs_;
    int labelCounter_{0};

    [[noreturn]] void unsupported(const char* what, int line) {
        throw runtime_error(string("RegIRGen: '") + what +
            "' is not yet supported in register codegen (Phase 2) — line "
            + to_string(line));
    }

    uint16_t allocReg() { return nextReg_++; }

    void pushScope() { scopes_.push_back({}); }
    void popScope()  { scopes_.pop_back(); }

    void declareVar(const string& name, uint16_t reg) {
        scopes_.back()[name] = reg;
    }
    uint16_t lookupVar(const string& name) {
        for (auto it = scopes_.rbegin(); it != scopes_.rend(); ++it) {
            auto f = it->find(name);
            if (f != it->end()) return f->second;
        }
        return 0xFFFFu;
    }

    uint32_t currentLine_ = 0;
    size_t emit(RInstr i) { i.line = currentLine_; curFn_->code.push_back(move(i)); return curFn_->code.size() - 1; }

    string newLabel() { return "L" + to_string(labelCounter_++); }
    void placeLabel(const string& lbl) { labelDefs_[lbl] = curFn_->code.size(); }

    string typeDescriptor(const string& typeAnnot) {
        if (typeAnnot == "int")    return "I";
        if (typeAnnot == "long")   return "J";
        if (typeAnnot == "float")  return "F";
        if (typeAnnot == "double") return "D";
        if (typeAnnot == "bool" || typeAnnot == "boolean") return "Z";
        if (typeAnnot == "char")   return "C";
        if (typeAnnot == "uint")   return "U";
        if (typeAnnot == "uint64") return "W";
        if (typeAnnot == "byte")   return "B";
        if (typeAnnot == "short")  return "S";
        if (typeAnnot == "int8")    return "B";
        if (typeAnnot == "int16")   return "S";
        if (typeAnnot == "int32")   return "I";
        if (typeAnnot == "uint8")   return "U";
        if (typeAnnot == "uint16")  return "U";
        if (typeAnnot == "uint32")  return "U";
        if (typeAnnot == "float32") return "F";
        if (typeAnnot == "float64") return "D";
        if (typeAnnot == "void" || typeAnnot.empty()) return "V";
        if (typeAnnot == "string" || typeAnnot == "String") return "T";   // primitive string, never a class ref
        if (typeAnnot.size() >= 2 && typeAnnot.substr(typeAnnot.size()-2) == "[]")
            return mangleArrayName(typeDescriptor(typeAnnot.substr(0, typeAnnot.size()-2)));
        return mangleNamespaceClass("", typeAnnot);
    }

    string mangleFreeFunc(const string& name, const vector<FuncStmt::Param>& params, const string& retType) {
        vector<string> argDescs;
        for (auto& p : params) argDescs.push_back(typeDescriptor(p.typeAnnot));
        string out = name + "(";
        for (auto& a : argDescs) out += a;
        out += ")" + typeDescriptor(retType);
        return out;
    }

    void collectSignatures(const Stmt* s) {
        if (auto* cls = dynamic_cast<const ClassDeclStmt*>(s)) {
            ClassInfo info;
            info.classRef = mangleNamespaceClass("", cls->name);
            string realBaseClass;
            for (auto& n : cls->baseList) {
                if (ifaceNames_.count(n)) info.interfaces.push_back(n);
                else if (realBaseClass.empty()) realBaseClass = n;
            }
            bool implicitObjectBase = realBaseClass.empty() && cls->name != "Object" && !cls->isStaticClass;
            info.baseClassRef = !realBaseClass.empty() ? mangleNamespaceClass("", realBaseClass)
                               : implicitObjectBase ? mangleNamespaceClass("", "Object") : "";
            info.baseClassName = !realBaseClass.empty() ? realBaseClass
                                : implicitObjectBase ? "Object" : "";
            info.isStaticClass = cls->isStaticClass;
            info.isNative = cls->isNative;
            info.isStruct = cls->isStruct && !cls->isNative;
            if (info.isStruct) anyStruct_ = true;
            classes_[cls->name] = info;
            for (auto& m : cls->members) {
                if (m.kind == ClassMember::Kind::Method && m.method) {
                    vector<string> argDescs;
                    argDescs.push_back(info.classRef);
                    for (auto& p : m.method->params) argDescs.push_back(typeDescriptor(p.typeAnnot));
                    string mref = mangleMethodRef(info.classRef, m.method->name,
                                                   vector<string>(argDescs.begin() + (cls->isStaticClass || m.isStatic ? 1 : 0), argDescs.end()),
                                                   typeDescriptor(m.method->returnType));
                    info.methodMap[m.method->name] = mref;
                    info.methodOverloads[m.method->name][(int)m.method->params.size()] = mref;
                    info.methodIsStatic[m.method->name] = cls->isStaticClass || m.isStatic;
                    // get_X()/set_X(v) methods ALSO register as a property
                    // named X — same naming-convention auto-detection the
                    // imported-compiled-module path already does (see the
                    // rfind("get_"/"set_", 0) branch above in loadAndLink,
                    // where this file's classes end up once compiled and
                    // re-imported elsewhere). This is what makes
                    // `obj.x = 5`/`float f = obj.x` sugar work for a
                    // native class declared with plain
                    // `public native T get_x(); public native void
                    // set_x(T value);` method pairs — the common
                    // Class::bindMethod convention — without needing
                    // separate `{ get; set; }` property syntax too.
                    // Kept ADDITIVE (methodMap above still has the plain
                    // name) so obj.get_x()/obj.set_x(v) keep working as
                    // ordinary explicit calls exactly as before.
                    if (m.method->name.rfind("get_", 0) == 0 && m.method->name.size() > 4)
                        info.propAccessors[m.method->name.substr(4)].first = mref;
                    else if (m.method->name.rfind("set_", 0) == 0 && m.method->name.size() > 4)
                        info.propAccessors[m.method->name.substr(4)].second = mref;
                } else if (m.kind == ClassMember::Kind::Field) {
                    info.fieldTypeDesc[m.fieldName] = typeDescriptor(m.fieldType);
                    info.fieldClassType[m.fieldName] = classNameFromTypeDescriptor(typeDescriptor(m.fieldType));
                    info.fieldIsStatic[m.fieldName] = cls->isStaticClass || m.isStatic;
                    if (!m.isStatic && !cls->isStaticClass) info.fieldOrder.push_back({m.fieldName, m.fieldType});
                    info.fieldIsPublicForLiteral[m.fieldName] = m.isPublic;
                } else if (m.kind == ClassMember::Kind::Property && m.property) {
                    string getRef = mangleMethodRef(info.classRef, "get_" + m.property->name, {}, typeDescriptor(m.property->typeName));
                    string setRef = mangleMethodRef(info.classRef, "set_" + m.property->name, {typeDescriptor(m.property->typeName)}, "V");
                    info.propAccessors[m.property->name] = {getRef, setRef};
                    info.propClassType[m.property->name] = classNameFromTypeDescriptor(typeDescriptor(m.property->typeName));
                    bool isStatic = cls->isStaticClass || m.isStatic;
                    info.propIsStatic[m.property->name] = isStatic;
                    info.methodIsStatic["get_" + m.property->name] = isStatic;
                    info.methodIsStatic["set_" + m.property->name] = isStatic;
                }
            }
            for (auto& ctor : cls->ctors) {
                vector<string> argDescs;
                for (auto& p : ctor.params) argDescs.push_back(typeDescriptor(p.typeAnnot));
                string ctorRef = mangleMethodRef(info.classRef, ".ctor", argDescs, "V");
                info.ctorByArity[(int)ctor.params.size()] = ctorRef;
            }
            classes_[cls->name] = move(info);
        } else if (auto* fn = dynamic_cast<const FuncStmt*>(s)) {
            if (fn->isMain) mainMethodRef_ = mangleFreeFunc(fn->name, fn->params, fn->returnType);
        } else if (auto* st = dynamic_cast<const StructDeclStmt*>(s)) {
            vector<pair<string,string>> fields;
            for (auto& f : st->fields) fields.push_back({f.name, typeDescriptor(f.typeName)});
            structFields_[st->name] = move(fields);
        } else if (auto* en = dynamic_cast<const EnumDeclStmt*>(s)) {
            if (en->isNative) {
                unordered_set<string> members;
                for (auto& en2 : en->enumerators) members.insert(en2.name);
                nativeEnums_[en->name] = move(members);
            } else {
                unordered_map<string,int64_t> vals;
                int64_t next = 0;
                for (auto& en2 : en->enumerators) {
                    int64_t v = en2.hasValue ? en2.value : next;
                    vals[en2.name] = v;
                    next = v + 1;
                }
                enums_[en->name] = move(vals);
            }
        }
    }

    void compileTopLevel(const Stmt* s) {
        if (auto* fn = dynamic_cast<const FuncStmt*>(s)) { compileFreeFunc(fn); return; }
        if (auto* cls = dynamic_cast<const ClassDeclStmt*>(s)) { compileClass(cls); return; }
        if (dynamic_cast<const PackageStmt*>(s) || dynamic_cast<const ImportStmt*>(s)
            || dynamic_cast<const DelegateDeclStmt*>(s)
            || dynamic_cast<const StructDeclStmt*>(s)) return;
        if (dynamic_cast<const EnumDeclStmt*>(s))   return;
        if (dynamic_cast<const InterfaceDeclStmt*>(s)) return;
        if (dynamic_cast<const ExtensionStmt*>(s))  unsupported("extension method", s->line);
    }

    void beginFunction(RFuncBC& fn) {
        curFn_ = &fn;
        nextReg_ = 0;
        scopes_.clear();
        pushScope();
        labelDefs_.clear();
        labelCounter_ = 0;
        loopStack_.clear();
        varClassType_.clear();
        pendingExcRegions_.clear();
    }

    void endFunction() {
        if (curFn_->code.empty() || curFn_->code.back().op != ROp::Ret)
            emit({}), curFn_->code.back().op = ROp::Ret;
        resolveLabels();
        resolveExceptionTable();
        RegOpt::optimizeFunction(*curFn_, optLevel_);
        curFn_->maxRegisters = nextReg_;
        popScope();
        curFn_ = nullptr;
    }

    void resolveExceptionTable() {
        for (auto& [startLbl, endLbl, handlerLbl, catchType] : pendingExcRegions_) {
            ExceptionTableEntry e;
            auto sit = labelDefs_.find(startLbl), eit = labelDefs_.find(endLbl), hit = labelDefs_.find(handlerLbl);
            if (sit == labelDefs_.end() || eit == labelDefs_.end() || hit == labelDefs_.end()) continue;
            e.startPC = (uint32_t)sit->second;
            e.endPC = (uint32_t)eit->second;
            e.handlerPC = (uint32_t)hit->second;
            e.catchType = catchType;
            curFn_->exceptionTable.push_back(e);
        }
    }

    void resolveLabels() {
        for (auto& ins : curFn_->code) {
            if (!ins.label.empty()) {
                auto it = labelDefs_.find(ins.label);
                if (it != labelDefs_.end()) ins.jumpTarget = (int32_t)it->second;
            }
            for (auto& sc : ins.switchTable) {
                auto it = labelDefs_.find(sc.second);
                if (it != labelDefs_.end()) sc.second = to_string(it->second);
            }
        }
    }

    void compileParams(RFuncBC& fn, const vector<FuncStmt::Param>& params, bool hasThis, const string& classRef) {
        if (params.size() > 254) {
            throw runtime_error("RegIRGen: method exceeds the 255-parameter "
                                 "limit (ClassParametersReachedException)");
        }
        if (hasThis) {
            declareVar("this", allocReg());
            if (!curClassName_.empty()) varClassType_["this"] = curClassName_;
        }
        for (auto& p : params) {
            declareVar(p.name, allocReg());
            if (classes_.count(p.typeAnnot)) varClassType_[p.name] = p.typeAnnot;
            noteArrayElemType(p.name, p.typeAnnot);
        }
        fn.maxArguments = (uint8_t)(params.size() + (hasThis ? 1 : 0));
        (void)classRef;
    }

    void compileFreeFunc(const FuncStmt* fn) {
        RFuncBC rfn;
        rfn.name = mangleFreeFunc(fn->name, fn->params, fn->returnType);
        beginFunction(rfn);
        compileParams(rfn, fn->params, false, "");
        for (auto& s : fn->body) compileStmt(s.get());
        endFunction();

        rfn.tableEntry.methodRef  = rfn.name;
        rfn.tableEntry.name       = fn->name;
        rfn.tableEntry.signature  = rfn.name.substr(rfn.name.find('('));
        rfn.tableEntry.ownerClass = "";
        rfn.tableEntry.flags      = MethodFlags::Public | MethodFlags::Static;
        rfn.tableEntry.maxRegisters = rfn.maxRegisters;
        rfn.tableEntry.maxArguments = rfn.maxArguments;
        prog_.functions.push_back(move(rfn));
    }

    void compileClass(const ClassDeclStmt* cls) {
        auto& info = classes_[cls->name];
        curClassName_ = cls->name;
        curClassIsStatic_ = cls->isStaticClass;

        ClassTableEntry ct;
        ct.classRef = info.classRef;
        ct.parent   = info.baseClassRef;
        ct.isValueType = info.isStruct;
        for (auto& ifaceName : info.interfaces) {
            InterfaceTableEntry ite;
            ite.interfaceClassRef = mangleNamespaceClass("", ifaceName);
            ct.interfaceSlots.push_back(move(ite));
        }
        for (auto& kv : info.methodMap) {
            auto ovIt = info.methodOverloads.find(kv.first);
            if (ovIt != info.methodOverloads.end() && ovIt->second.size() > 1) {
                for (auto& akv : ovIt->second) {
                    ct.virtualMethods.push_back(akv.second);
                    if (info.methodIsStatic.count(kv.first) && info.methodIsStatic[kv.first])
                        ct.staticMethodRefs.push_back(akv.second);
                }
            } else {
                ct.virtualMethods.push_back(kv.second);
                if (info.methodIsStatic.count(kv.first) && info.methodIsStatic[kv.first])
                    ct.staticMethodRefs.push_back(kv.second);
            }
        }

        for (auto& m : cls->members) {
            if (m.kind == ClassMember::Kind::Field) {
                FieldTableEntry fte;
                fte.name = m.fieldName;
                fte.typeDescriptor = info.fieldTypeDesc[m.fieldName];
                fte.fieldRef = mangleFieldRef(info.classRef, m.fieldName, fte.typeDescriptor);
                if (cls->isStaticClass || m.isStatic) {
                    fte.flags = (uint32_t)MethodFlags::Static;
                    if (m.fieldInit)
                        pendingStaticInits_.push_back({info.classRef, cls->name, m.fieldName, fte.typeDescriptor, m.fieldInit.get()});
                }
                ct.fields.push_back(move(fte));
            } else if (m.kind == ClassMember::Kind::Method && m.method) {
                if (!m.method->isNative) compileMethod(cls, m, info);
            } else if (m.kind == ClassMember::Kind::Property && m.property) {
                compileProperty(cls, m, info);
                if (m.property->initializer && (cls->isStaticClass || m.isStatic)) {
                    pendingStaticInits_.push_back({info.classRef, cls->name, "__" + m.property->name,
                                                    typeDescriptor(m.property->typeName), m.property->initializer.get()});
                }
                PropertyTableEntry pte;
                pte.name = m.property->name;
                pte.typeDescriptor = typeDescriptor(m.property->typeName);
                auto acc = info.propAccessors[m.property->name];
                pte.getterMethodRef = acc.first;
                pte.setterMethodRef = acc.second;
                pte.isStatic = info.propIsStatic.count(m.property->name) && info.propIsStatic[m.property->name];
                ct.properties.push_back(move(pte));
                if (m.property->hasGet || m.property->autoGet) ct.virtualMethods.push_back(acc.first);
                if (m.property->hasSet || m.property->autoSet) ct.virtualMethods.push_back(acc.second);
            } else if (m.kind == ClassMember::Kind::AsmMethod) {
                unsupported("@asm method", cls->line);
            }
        }

        if (!cls->isStaticClass) {
            if (cls->ctors.empty()) {
                CtorDecl def;
                def.isPublic = true;
                def.line = cls->line;
                compileCtor(cls, def, info);
            } else {
                for (auto& ctor : cls->ctors) if (!ctor.isNative) compileCtor(cls, ctor, info);
            }
        }

        if (cls->hasStaticInit) compileStaticInit(cls, info, ct);

        prog_.classTable.push_back(move(ct));
        curClassName_.clear();
        curClassIsStatic_ = false;
    }

    void compileStaticInit(const ClassDeclStmt* cls, ClassInfo& info, ClassTableEntry& ct) {
        RFuncBC rfn;
        rfn.name = mangleMethodRef(info.classRef, ".cctor", {}, "V");
        beginFunction(rfn);
        compileParams(rfn, {}, false, info.classRef);
        bool prevIsStatic = curClassIsStatic_;
        curClassIsStatic_ = true;
        for (auto& s : cls->staticInitStmts) compileStmt(s.get());
        curClassIsStatic_ = prevIsStatic;
        endFunction();

        rfn.tableEntry.methodRef  = rfn.name;
        rfn.tableEntry.name       = ".cctor";
        rfn.tableEntry.ownerClass = info.classRef;
        rfn.tableEntry.flags      = MethodFlags::Public | MethodFlags::Static;
        rfn.tableEntry.maxRegisters = rfn.maxRegisters;
        rfn.tableEntry.maxArguments = rfn.maxArguments;
        string cctorName = rfn.name;
        prog_.functions.push_back(move(rfn));

        ct.staticInitMethodRef = cctorName;
    }

    void compileMethod(const ClassDeclStmt* cls, const ClassMember& m, ClassInfo& info) {
        auto& fn = *m.method;
        bool isStaticCtx = cls->isStaticClass || m.isStatic;
        RFuncBC rfn;
        auto ovIt = info.methodOverloads.find(fn.name);
        rfn.name = (ovIt != info.methodOverloads.end() && ovIt->second.count((int)fn.params.size()))
                   ? ovIt->second.at((int)fn.params.size())
                   : info.methodMap[fn.name];
        methodParamsByRef_[rfn.name] = &fn.params;
        beginFunction(rfn);
        compileParams(rfn, fn.params, !isStaticCtx, info.classRef);
        for (auto& s : fn.body) compileStmt(s.get());
        endFunction();

        rfn.tableEntry.methodRef  = rfn.name;
        rfn.tableEntry.name       = fn.name;
        rfn.tableEntry.signature  = rfn.name.substr(rfn.name.find('('));
        rfn.tableEntry.ownerClass = info.classRef;
        rfn.tableEntry.flags = (m.isPublic ? MethodFlags::Public : MethodFlags::Private);
        if (isStaticCtx)    rfn.tableEntry.flags = rfn.tableEntry.flags | MethodFlags::Static;
        if (m.isOverride)   rfn.tableEntry.flags = rfn.tableEntry.flags | MethodFlags::Virtual;
        if (m.isAbstract)   rfn.tableEntry.flags = rfn.tableEntry.flags | MethodFlags::Abstract;
        if (m.isFinal)      rfn.tableEntry.flags = rfn.tableEntry.flags | MethodFlags::Final;
        if (fn.isNative)    rfn.tableEntry.flags = rfn.tableEntry.flags | MethodFlags::Native;
        if (fn.isAsync)     rfn.tableEntry.flags = rfn.tableEntry.flags | MethodFlags::Async;
        if (fn.isGenerator) rfn.tableEntry.flags = rfn.tableEntry.flags | MethodFlags::Generator;
        rfn.tableEntry.maxRegisters = rfn.maxRegisters;
        rfn.tableEntry.maxArguments = rfn.maxArguments;
        prog_.functions.push_back(move(rfn));
    }

    void compileProperty(const ClassDeclStmt* cls, const ClassMember& m, ClassInfo& info) {
        auto& prop = *m.property;
        auto refs = info.propAccessors[prop.name];
        string backing = "__" + prop.name;
        bool isStatic = cls->isStaticClass || m.isStatic;

        if (prop.hasGet || prop.autoGet) {
            RFuncBC getter;
            getter.name = refs.first;
            beginFunction(getter);
            if (!isStatic) declareVar("this", allocReg());
            getter.maxArguments = isStatic ? 0 : 1;
            if (prop.autoGet) {
                uint16_t r = allocReg();
                if (isStatic)
                    emit({ROp::LdSFld, r, 0, 0, 0, 0, cpFieldRef(info.classRef, backing, typeDescriptor(prop.typeName))});
                else
                    emit({ROp::LdFld, r, lookupVar("this"), 0, 0,0, cpFieldRef(info.classRef, backing, typeDescriptor(prop.typeName))});
                emit(retInstr(r));
            } else {
                for (auto& s : prop.getBody) compileStmt(s.get());
            }
            endFunction();
            getter.tableEntry.methodRef = refs.first;
            getter.tableEntry.name = "get_" + prop.name;
            getter.tableEntry.ownerClass = info.classRef;
            getter.tableEntry.flags = isStatic ? (MethodFlags::Public | MethodFlags::Static) : MethodFlags::Public;
            getter.tableEntry.maxRegisters = getter.maxRegisters;
            getter.tableEntry.maxArguments = getter.maxArguments;
            prog_.functions.push_back(move(getter));
        }
        if (prop.hasSet || prop.autoSet) {
            RFuncBC setter;
            setter.name = refs.second;
            beginFunction(setter);
            if (!isStatic) declareVar("this", allocReg());
            declareVar("value", allocReg());
            setter.maxArguments = isStatic ? 1 : 2;
            if (prop.autoSet) {
                if (isStatic)
                    emit({ROp::StSFld, 0, lookupVar("value"), 0, 0, 0, cpFieldRef(info.classRef, backing, typeDescriptor(prop.typeName))});
                else
                    emit({ROp::StFld, 0, lookupVar("this"), lookupVar("value"), 0,0, cpFieldRef(info.classRef, backing, typeDescriptor(prop.typeName))});
                emit({ROp::Ret});
            } else {
                for (auto& s : prop.setBody) compileStmt(s.get());
            }
            endFunction();
            setter.tableEntry.methodRef = refs.second;
            setter.tableEntry.name = "set_" + prop.name;
            setter.tableEntry.ownerClass = info.classRef;
            setter.tableEntry.flags = isStatic ? (MethodFlags::Public | MethodFlags::Static) : MethodFlags::Public;
            setter.tableEntry.maxRegisters = setter.maxRegisters;
            setter.tableEntry.maxArguments = setter.maxArguments;
            prog_.functions.push_back(move(setter));
        }
        (void)cls;
    }

    void compileCtor(const ClassDeclStmt* cls, const CtorDecl& ctor, ClassInfo& info) {
        RFuncBC rfn;
        vector<string> argDescs;
        for (auto& p : ctor.params) argDescs.push_back(typeDescriptor(p.typeAnnot));
        rfn.name = mangleMethodRef(info.classRef, ".ctor", argDescs, "V");
        methodParamsByRef_[rfn.name] = &ctor.params;
        beginFunction(rfn);
        compileParams(rfn, ctor.params, true, info.classRef);

        if (ctor.hasBaseCall && !info.baseClassRef.empty()) {
            vector<uint16_t> argRegs;
            argRegs.push_back(lookupVar("this"));
            for (auto& a : ctor.baseArgs) argRegs.push_back(compileExpr(a.get()));
            string baseCtorRef;
            auto bcit = classes_.find(info.baseClassName);
            auto bait = bcit != classes_.end() ? bcit->second.ctorByArity.find((int)ctor.baseArgs.size())
                                                : unordered_map<int,string>::iterator{};
            if (bcit != classes_.end() && bait != bcit->second.ctorByArity.end()) {
                baseCtorRef = bait->second;
            } else {
                vector<string> baseArgDescs(ctor.baseArgs.size(), "I");
                baseCtorRef = mangleMethodRef(info.baseClassRef, ".ctor", baseArgDescs, "V");
            }
            emitCall(ROp::CallDirect, argRegs, baseCtorRef);
        } else if (!info.baseClassRef.empty()) {
            auto bcit = classes_.find(info.baseClassName);
            if (bcit != classes_.end()) {
                auto bait = bcit->second.ctorByArity.find(0);
                if (bait != bcit->second.ctorByArity.end()) {
                    emitCall(ROp::CallDirect, {lookupVar("this")}, bait->second);
                }
            }
        }
        for (auto& fm : cls->members) {
            if (fm.kind == ClassMember::Kind::Field && fm.fieldInit && !fm.isStatic && !cls->isStaticClass) {
                uint16_t v = compileExpr(fm.fieldInit.get());
                emit({ROp::StFld, 0, lookupVar("this"), v, 0, 0,
                      cpFieldRef(info.classRef, fm.fieldName, info.fieldTypeDesc[fm.fieldName])});
            }
            // [Export] float baseY = 8.0f;  — after the script's own value is stored, ask
            // the host (System.__ExportField); a value from the host overwrites it.
            if (fm.kind == ClassMember::Kind::Field && !fm.isStatic && !cls->isStaticClass) {
                bool exported = false;
                string exportKey;
                for (auto& a : fm.attrs) if (a.name == "Export") {
                    exported = true;
                    if (!a.args.empty()) {                        // [Export("config.path")]
                        exportKey = a.args[0];
                        if (exportKey.size() >= 2 && (exportKey.front() == '"' || exportKey.front() == '\'')
                            && exportKey.back() == exportKey.front())
                            exportKey = exportKey.substr(1, exportKey.size() - 2);
                    }
                    break;
                }
                if (exported) {
                    auto strReg = [&](const string& text) {
                        uint16_t r = allocReg();
                        RInstr li; li.op = ROp::LdStr; li.rd = r; li.cpIndex = prog_.constPool.internString(text);
                        emit(li);
                        return r;
                    };
                    uint16_t a1 = strReg(cls->name), a2 = strReg(fm.fieldName), a3 = strReg(fm.fieldType);
                    uint16_t a4 = strReg(exportKey);
                    emitCall(ROp::CallStatic, {lookupVar("this"), a1, a2, a3, a4},
                             mangleMethodRef(mangleNamespaceClass("", "System"), "__ExportField",
                                             {"?", "?", "?", "?", "?"}, "V"));
                }
            }
            if (fm.kind == ClassMember::Kind::Property && fm.property && fm.property->initializer
                && !fm.isStatic && !cls->isStaticClass) {
                uint16_t v = compileExpr(fm.property->initializer.get());
                emit({ROp::StFld, 0, lookupVar("this"), v, 0, 0,
                      cpFieldRef(info.classRef, "__" + fm.property->name, typeDescriptor(fm.property->typeName))});
            }
        }
        for (auto& s : ctor.body) compileStmt(s.get());
        endFunction();

        rfn.tableEntry.methodRef = rfn.name;
        rfn.tableEntry.name = ".ctor";
        rfn.tableEntry.ownerClass = info.classRef;
        rfn.tableEntry.flags = MethodFlags::Public;
        rfn.tableEntry.maxRegisters = rfn.maxRegisters;
        rfn.tableEntry.maxArguments = rfn.maxArguments;
        prog_.functions.push_back(move(rfn));
        (void)cls;
    }

    size_t emitCall(ROp op, const vector<uint16_t>& argRegsInOrder, const string& methodRef) {
        RInstr i; i.op = op;
        i.callArgs = argRegsInOrder;
        i.immInt = (int64_t)argRegsInOrder.size();
        i.cpIndex = prog_.constPool.internMethodRef(methodRef);
        return emit(i);
    }

    uint32_t cpFieldRef(const string& classRef, const string& fieldName, const string& typeDesc) {
        return prog_.constPool.internFieldRef(mangleFieldRef(classRef, fieldName, typeDesc));
    }

    RInstr retInstr(uint16_t r) { RInstr i; i.op = ROp::RetVal; i.rs1 = r; return i; }

    void compileStmt(const Stmt* s) {
        if (!s) return;
        if (s->line > 0) currentLine_ = (uint32_t)s->line;
        if (auto* x = dynamic_cast<const ExprStmt*>(s))     { compileExprDiscard(x->expr.get()); return; }
        if (auto* x = dynamic_cast<const VarStmt*>(s))      { compileVarDecl(x); return; }
        if (auto* x = dynamic_cast<const BlockStmt*>(s))    { pushScope(); for (auto& st : x->body) compileStmt(st.get()); popScope(); return; }
        if (auto* x = dynamic_cast<const IfStmt*>(s))       { compileIf(x); return; }
        if (auto* x = dynamic_cast<const WhileStmt*>(s))    { compileWhile(x); return; }
        if (auto* x = dynamic_cast<const ForStmt*>(s))      { compileFor(x); return; }
        if (dynamic_cast<const BreakStmt*>(s))    { compileBreak(s->line); return; }
        if (dynamic_cast<const ContinueStmt*>(s)) { compileContinue(s->line); return; }
        if (auto* x = dynamic_cast<const ReturnStmt*>(s))   { compileReturn(x); return; }
        if (auto* x = dynamic_cast<const LockOpStmt*>(s)) {
            VarExpr ve; ve.line = x->line; ve.name = x->var;
            uint16_t r = compileValue(&ve);
            emit({x->enter ? ROp::LockEnter : ROp::LockExit, 0, r});
            return;
        }
        if (auto* x = dynamic_cast<const YieldStmt*>(s)) {
            if (x->isBreak) { emit({ROp::Ret}); return; }
            uint16_t r = compileValue(x->val.get());
            emit({ROp::Yield, 0, r});
            return;
        }
        if (auto* x = dynamic_cast<const PrintStmt*>(s))    { compilePrintStmt(x); return; }
        if (auto* x = dynamic_cast<const TryCatchStmt*>(s)) { compileTryCatch(x); return; }
        if (auto* x = dynamic_cast<const ThrowStmt*>(s))    { compileThrow(x); return; }
        if (auto* x = dynamic_cast<const ForRangeStmt*>(s)) { compileForRange(x); return; }
        if (auto* x = dynamic_cast<const ForEachStmt*>(s))  { compileForEach(x); return; }
        if (dynamic_cast<const AsmStmt*>(s))      unsupported("inline asm", s->line);
    }

    static bool isKnownFreshLiteral(const Expr* e) {
        return dynamic_cast<const NumExpr*>(e) || dynamic_cast<const StrExpr*>(e)
            || dynamic_cast<const BoolExpr*>(e) || dynamic_cast<const NullExpr*>(e);
    }

    void widenIfNeeded(uint16_t reg, const string& declaredType) {
        if (declaredType == "long" || declaredType == "double" || declaredType == "float")
            emit({ROp::Cast, reg, reg, 0, 0, 0, 0xFFFFFFFFu, -1, typeDescriptor(declaredType)});
    }

    uint16_t compileListLiteralInit(const ArrLitExpr* lit) {
        NewExpr synthNew; synthNew.typeName = "List"; synthNew.line = lit->line;
        uint16_t listReg = compileNew(&synthNew);
        for (auto& elemExpr : lit->elems) {
            uint16_t elemReg = compileExpr(elemExpr.get());
            RInstr i; i.op = ROp::CallVirtual;
            i.callArgs = {listReg, elemReg};
            i.immInt = 2;
            i.cpIndex = prog_.constPool.internMethodRef("Add");
            emit(i);
            uint16_t discard = allocReg();
            emit({ROp::MovResult, discard});
        }
        return listReg;
    }

    // ---- value types (`struct`) ----
    bool anyStruct_{false};
    bool isStructType(const string& n) const { auto it = classes_.find(n); return it != classes_.end() && it->second.isStruct; }
    static bool isLvalueLike(const Expr* e) {
        return dynamic_cast<const VarExpr*>(e) || dynamic_cast<const FieldExpr*>(e) || dynamic_cast<const IndexExpr*>(e) || dynamic_cast<const ThisExpr*>(e);
    }
    // an expression used as a VALUE (assigned, passed, returned): a struct read from a variable/field/element is copied
    uint16_t compileValue(const Expr* e) {
        uint16_t r = compileExpr(e);
        if (!anyStruct_ || !isLvalueLike(e) || !isStructType(exprClassType(e))) return r;
        uint16_t out = allocReg();
        emitCall(ROp::CallStatic, {r}, mangleMethodRef(mangleNamespaceClass("", "System"), "__CopyVal", {"?"}, "?"));
        emit({ROp::MovResult, out});
        return out;
    }
    uint16_t newZeroStruct(const string& cls) {
        uint16_t r = allocReg();
        emit({ROp::NewObj, r, 0, 0, 0, 0, prog_.constPool.internClassRef(classes_[cls].classRef)});
        return r;
    }

    void compileVarDecl(const VarStmt* s) {
        if (isStructType(s->typeAnnot) && (!s->hasInit || dynamic_cast<const NullExpr*>(s->init.get()))) {      // `Vec v;` is the zero value, never null
            uint16_t zr = newZeroStruct(s->typeAnnot);
            declareVar(s->name, zr);
            varClassType_[s->name] = s->typeAnnot;
            return;
        }
        uint16_t r;
        auto* arrLit = s->init ? dynamic_cast<const ArrLitExpr*>(s->init.get()) : nullptr;
        if (s->typeAnnot == "List" && arrLit) {
            r = compileListLiteralInit(arrLit);
        } else if (s->init && isKnownFreshLiteral(s->init.get())) {
            r = compileExpr(s->init.get());
        } else if (s->init) {
            r = allocReg();
            uint16_t initReg = compileValue(s->init.get());
            if (initReg != r) emit({ROp::Mov, r, initReg});
        } else {
            r = allocReg();
            emit({ROp::LdNull, r});
        }
        if (s->init) widenIfNeeded(r, s->typeAnnot);
        declareVar(s->name, r);
        noteArrayElemType(s->name, s->typeAnnot);
        if (classes_.count(s->typeAnnot)) varClassType_[s->name] = s->typeAnnot;
        else if (s->typeAnnot.empty() && s->init && isStructType(exprClassType(s->init.get()))) varClassType_[s->name] = exprClassType(s->init.get());
        else if (dynamic_cast<const StructLitExpr*>(s->init.get())) varClassType_[s->name] = static_cast<const StructLitExpr*>(s->init.get())->typeName;
        else if (auto* ne = dynamic_cast<const NewExpr*>(s->init.get())) {
            if (classes_.count(ne->typeName)) varClassType_[s->name] = ne->typeName;
        } else if (s->init && dynamic_cast<const TupleLitExpr*>(s->init.get())) {
            varClassType_[s->name] = "Tuple";
        } else if (s->init && dynamic_cast<const DictLitExpr*>(s->init.get())) {
            varClassType_[s->name] = "Dictionary";
        }
    }

    void compileIf(const IfStmt* s) {
        uint16_t c = compileExpr(s->cond.get());
        string elseLbl = newLabel(), endLbl = newLabel();
        RInstr bf; bf.op = ROp::BrFalse; bf.rs1 = c; bf.label = elseLbl; emit(bf);
        compileStmt(s->then_.get());
        RInstr j; j.op = ROp::Jmp; j.label = endLbl; emit(j);
        placeLabel(elseLbl);
        if (s->else_) compileStmt(s->else_.get());
        placeLabel(endLbl);
    }

    void compileWhile(const WhileStmt* s) {
        string topLbl = newLabel(), endLbl = newLabel();
        placeLabel(topLbl);
        uint16_t c = compileExpr(s->cond.get());
        RInstr bf; bf.op = ROp::BrFalse; bf.rs1 = c; bf.label = endLbl; emit(bf);
        loopStack_.push_back({{}, {}, topLbl});
        compileStmt(s->body.get());
        RInstr j; j.op = ROp::Jmp; j.label = topLbl; emit(j);
        placeLabel(endLbl);
        patchLoopExits(endLbl, topLbl);
        loopStack_.pop_back();
    }

    void compileFor(const ForStmt* s) {
        pushScope();
        if (s->init) compileStmt(s->init.get());
        string topLbl = newLabel(), endLbl = newLabel(), incrLbl = newLabel();
        placeLabel(topLbl);
        if (s->cond) {
            uint16_t c = compileExpr(s->cond.get());
            RInstr bf; bf.op = ROp::BrFalse; bf.rs1 = c; bf.label = endLbl; emit(bf);
        }
        loopStack_.push_back({{}, {}, incrLbl});
        compileStmt(s->body.get());
        placeLabel(incrLbl);
        if (s->incr) compileExprDiscard(s->incr.get());
        RInstr j; j.op = ROp::Jmp; j.label = topLbl; emit(j);
        placeLabel(endLbl);
        patchLoopExits(endLbl, incrLbl);
        loopStack_.pop_back();
        popScope();
    }

    uint16_t emitVirtualCall0(uint16_t objReg, const string& methodName) {
        RInstr i; i.op = ROp::CallVirtual;
        i.callArgs = {objReg};
        i.immInt = 1;
        i.cpIndex = prog_.constPool.internMethodRef(methodName);
        emit(i);
        uint16_t r = allocReg();
        emit({ROp::MovResult, r});
        return r;
    }

    void compileForEachIterable(const ForEachStmt* s, const string& clsType) {
        pushScope();
        uint16_t obj = compileExpr(s->iterable.get());
        uint16_t iterReg = emitVirtualCall0(obj, "Iterator");
        if (!s->varType.empty() && classes_.count(s->varType)) varClassType_[s->var] = s->varType;

        string topLbl = newLabel(), endLbl = newLabel(), incrLbl = newLabel();
        placeLabel(topLbl);
        uint16_t hasNextReg = emitVirtualCall0(iterReg, "HasNext");
        RInstr bf; bf.op = ROp::BrFalse; bf.rs1 = hasNextReg; bf.label = endLbl; emit(bf);
        uint16_t itemReg = emitVirtualCall0(iterReg, "Next");
        declareVar(s->var, itemReg);
        loopStack_.push_back({{}, {}, incrLbl});
        compileStmt(s->body.get());
        placeLabel(incrLbl);
        RInstr j; j.op = ROp::Jmp; j.label = topLbl; emit(j);
        placeLabel(endLbl);
        patchLoopExits(endLbl, incrLbl);
        loopStack_.pop_back();
        popScope();
    }

    void compileForEach(const ForEachStmt* s) {
        allowRefReturn_ = true;
        string clsType = exprClassType(s->iterable.get());
        allowRefReturn_ = false;
        if (!clsType.empty() && clsType != "String" && classes_.count(clsType)
            && classImplementsInterface(clsType, "Iterable")) {
            compileForEachIterable(s, clsType);
            return;
        }
        pushScope();
        uint16_t arr = compileExpr(s->iterable.get());
        uint16_t lenReg = allocReg();
        emit({ROp::LdLen, lenReg, arr});
        uint16_t idxReg = allocReg();
        emit({ROp::LdcInt, idxReg, 0, 0, (int64_t)0});
        string topLbl = newLabel(), endLbl = newLabel(), incrLbl = newLabel();
        placeLabel(topLbl);
        uint16_t cmp = allocReg();
        emit({ROp::CLt, cmp, idxReg, lenReg});
        RInstr bf; bf.op = ROp::BrFalse; bf.rs1 = cmp; bf.label = endLbl; emit(bf);
        uint16_t varReg = allocReg();
        emit({ROp::LdElem, varReg, arr, idxReg});
        declareVar(s->var, varReg);
        // `for (Enemy e in enemies)`: the loop variable is an Enemy, so `e.Hp` / `e.Heal()` resolve like any local
        if (!s->varType.empty() && classes_.count(s->varType)) varClassType_[s->var] = s->varType;
        loopStack_.push_back({{}, {}, incrLbl});
        compileStmt(s->body.get());
        placeLabel(incrLbl);
        emit({ROp::Inc, idxReg, idxReg});
        RInstr j; j.op = ROp::Jmp; j.label = topLbl; emit(j);
        placeLabel(endLbl);
        patchLoopExits(endLbl, incrLbl);
        loopStack_.pop_back();
        popScope();
    }

    void compileForRange(const ForRangeStmt* s) {
        pushScope();
        uint16_t idxReg = compileExpr(s->start.get());
        declareVar(s->var, idxReg);
        uint16_t endReg = compileExpr(s->end.get());
        string topLbl = newLabel(), endLbl = newLabel(), incrLbl = newLabel();
        placeLabel(topLbl);
        uint16_t cmp = allocReg();
        emit({s->inclusive ? ROp::CLe : ROp::CLt, cmp, idxReg, endReg});
        RInstr bf; bf.op = ROp::BrFalse; bf.rs1 = cmp; bf.label = endLbl; emit(bf);
        loopStack_.push_back({{}, {}, incrLbl});
        compileStmt(s->body.get());
        placeLabel(incrLbl);
        if (s->step) {
            uint16_t stepReg = compileExpr(s->step.get());
            emit({ROp::Add, idxReg, idxReg, stepReg});
        } else {
            emit({ROp::Inc, idxReg, idxReg});
        }
        RInstr j; j.op = ROp::Jmp; j.label = topLbl; emit(j);
        placeLabel(endLbl);
        patchLoopExits(endLbl, incrLbl);
        loopStack_.pop_back();
        popScope();
    }

    void compileThrow(const ThrowStmt* s) {
        if (!s->val) { emit({ROp::Rethrow}); return; }
        uint16_t r = compileExpr(s->val.get());
        emit({ROp::Throw, 0, r});
    }

    void compileTryCatch(const TryCatchStmt* s) {
        string tryStart = newLabel(), tryEnd = newLabel(), afterAll = newLabel();
        placeLabel(tryStart);
        pushScope();
        compileStmt(s->tryBlock.get());
        popScope();
        placeLabel(tryEnd);
        { RInstr j; j.op = ROp::Jmp; j.label = afterAll; emit(j); }

        for (auto& c : s->catches) {
            string cl = newLabel();
            placeLabel(cl);
            pushScope();
            uint16_t excReg = allocReg();
            emit({ROp::MovException, excReg});
            if (!c.var.empty()) {
                declareVar(c.var, excReg);
                if (classes_.count(c.type)) varClassType_[c.var] = c.type;
            }
            compileStmt(c.block.get());
            popScope();
            { RInstr j; j.op = ROp::Jmp; j.label = afterAll; emit(j); }
            pendingExcRegions_.push_back({tryStart, tryEnd, cl, c.type});
        }

        if (s->finallyBlock) {
            string propagateStart = newLabel();
            placeLabel(propagateStart);
            pushScope();
            compileStmt(s->finallyBlock.get());
            popScope();
            emit({ROp::Rethrow});
            pendingExcRegions_.push_back({tryStart, propagateStart, propagateStart, ""});
        }

        placeLabel(afterAll);
        if (s->finallyBlock) {
            pushScope();
            compileStmt(s->finallyBlock.get());
            popScope();
        }
    }

    void patchLoopExits(const string& endLbl, const string& contLbl) {
        auto& ctx = loopStack_.back();
        for (auto idx : ctx.breakPatches)    curFn_->code[idx].label = endLbl;
        for (auto idx : ctx.continuePatches) curFn_->code[idx].label = contLbl;
    }

    void compileBreak(int line) {
        if (loopStack_.empty()) throw runtime_error("RegIRGen: 'break' outside a loop, line " + to_string(line));
        RInstr j; j.op = ROp::Jmp; size_t idx = emit(j);
        loopStack_.back().breakPatches.push_back(idx);
    }
    void compileContinue(int line) {
        if (loopStack_.empty()) throw runtime_error("RegIRGen: 'continue' outside a loop, line " + to_string(line));
        RInstr j; j.op = ROp::Jmp; size_t idx = emit(j);
        loopStack_.back().continuePatches.push_back(idx);
    }

    void compileReturn(const ReturnStmt* s) {
        if (!fallbackCtxStack_.empty()) {
            auto& ctx = fallbackCtxStack_.back();
            if (s->val) {
                uint16_t r = compileValue(s->val.get());
                emit({ROp::Mov, ctx.resultReg, r});
            }
            RInstr j; j.op = ROp::Jmp; j.label = ctx.endLabel; emit(j);
            return;
        }
        if (s->val) { uint16_t r = compileValue(s->val.get()); emit(retInstr(r)); }
        else emit({ROp::Ret});
    }

    void compilePrintStmt(const PrintStmt* s) {
        uint16_t r = compileExpr(s->val.get());
        emitCall(ROp::CallStatic, {r}, mangleMethodRef(mangleNamespaceClass("", "System"), "Println", {"?"}, "V"));
    }

    uint16_t compileExpr(const Expr* e) {
        if (substituteNode_ && e == substituteNode_) return substituteReg_;
        if (e && e->line > 0) currentLine_ = (uint32_t)e->line;
        if (auto* x = dynamic_cast<const NumExpr*>(e)) {
            uint16_t r = allocReg();
            bool isInt = !x->isFloatLiteral && (x->v == (int64_t)x->v);
            bool fitsInt32 = isInt && x->v >= (double)INT32_MIN && x->v <= (double)INT32_MAX;
            RInstr i; i.rd = r;
            if (!isInt) { i.op = ROp::LdcDouble; i.immFloat = x->v; }
            else if (fitsInt32) { i.op = ROp::LdcInt; i.immInt = (int64_t)x->v; }
            else { i.op = ROp::LdcLong; i.immInt = (int64_t)x->v; }
            emit(i);
            return r;
        }
        if (auto* x = dynamic_cast<const StrExpr*>(e)) {
            uint16_t r = allocReg();
            RInstr i; i.op = ROp::LdStr; i.rd = r; i.cpIndex = prog_.constPool.internString(x->v);
            emit(i);
            return r;
        }
        if (auto* x = dynamic_cast<const BoolExpr*>(e)) {
            uint16_t r = allocReg();
            emit({ROp::LdcBool, r, 0, 0, x->v ? 1 : 0});
            return r;
        }
        if (dynamic_cast<const NullExpr*>(e)) { uint16_t r = allocReg(); emit({ROp::LdNull, r}); return r; }
        if (dynamic_cast<const ThisExpr*>(e)) {
            uint16_t r = lookupVar("this");
            if (r == 0xFFFFu) throw runtime_error("RegIRGen: 'this' used outside an instance method, line " + to_string(e->line));
            return r;
        }
        if (auto* x = dynamic_cast<const VarExpr*>(e)) return compileVarRead(x);
        if (auto* x = dynamic_cast<const AsExpr*>(e)) {        // `v as T`: v if it is a T, otherwise null
            uint16_t obj = compileValue(x->operand.get());
            uint16_t flag = allocReg(), result = allocReg();
            RInstr is; is.op = ROp::IsInst; is.rd = flag; is.rs1 = obj; is.label = x->targetType; emit(is);
            emit({ROp::Mov, result, obj});
            string endLbl = newLabel();
            RInstr bt; bt.op = ROp::BrTrue; bt.rs1 = flag; bt.label = endLbl; emit(bt);
            emit({ROp::LdNull, result});
            placeLabel(endLbl);
            return result;
        }
        if (auto* x = dynamic_cast<const AwaitExpr*>(e)) {
            uint16_t t = compileValue(x->operand.get());
            uint16_t d = allocReg();
            emit({ROp::Await, d, t});
            return d;
        }
        if (auto* x = dynamic_cast<const UnaryExpr*>(e)) return compileUnary(x);
        if (auto* x = dynamic_cast<const BinaryExpr*>(e)) return compileBinary(x);
        if (auto* x = dynamic_cast<const AssignExpr*>(e)) return compileAssign(x);
        if (auto* x = dynamic_cast<const PostfixExpr*>(e)) return compilePostfix(x);
        if (auto* x = dynamic_cast<const TernaryExpr*>(e)) return compileTernary(x);
        if (auto* x = dynamic_cast<const NullCoalesceExpr*>(e)) return compileNullCoalesce(x);
        if (auto* x = dynamic_cast<const CallExpr*>(e)) return compileCall(x);
        if (auto* x = dynamic_cast<const NamespacedExpr*>(e)) return compileCall(nullptr, x, nullptr);
        if (auto* x = dynamic_cast<const FieldExpr*>(e)) return compileFieldGet(x);
        if (auto* x = dynamic_cast<const IndexExpr*>(e)) return compileIndexGet(x);
        if (auto* x = dynamic_cast<const NewExpr*>(e)) return compileNew(x);
        if (auto* x = dynamic_cast<const NewArrayExpr*>(e)) return compileNewArray(x);
        if (auto* x = dynamic_cast<const ArrLitExpr*>(e)) return compileArrLit(x);
        if (auto* x = dynamic_cast<const TupleLitExpr*>(e)) {
            auto cit = classes_.find("Tuple");
            if (cit == classes_.end())
                throw runtime_error("RegIRGen: Type not found Tuple");
            uint16_t r = allocReg();
            emit({ROp::NewObj, r, 0, 0, 0, 0, prog_.constPool.internClassRef(mangleNamespaceClass("", "Tuple"))});
            vector<uint16_t> argRegs{r};
            for (auto& el : x->elems) argRegs.push_back(compileExpr(el.get()));
            auto ait = cit->second.ctorByArity.find((int)x->elems.size());
            if (ait == cit->second.ctorByArity.end())
                throw runtime_error("RegIRGen: no Tuple constructor accepts " + to_string(x->elems.size())
                                     + " element(s) — Tuple supports 1 to 6 elements.");
            emitCall(ROp::CallDirect, argRegs, ait->second);
            return r;
        }
        if (auto* x = dynamic_cast<const DictLitExpr*>(e)) {
            auto cit = classes_.find("Dictionary");
            if (cit == classes_.end())
                throw runtime_error("RegIRGen: Type not found Dictionary");
            NewExpr synthNew; synthNew.typeName = "Dictionary"; synthNew.line = x->line;
            uint16_t dictReg = compileNew(&synthNew);
            for (size_t i = 0; i < x->keys.size(); ++i) {
                uint16_t keyReg = compileExpr(x->keys[i].get());
                uint16_t valReg = compileValue(x->values[i].get());
                RInstr ci; ci.op = ROp::CallVirtual;
                ci.callArgs = {dictReg, keyReg, valReg};
                ci.immInt = 3;
                ci.cpIndex = prog_.constPool.internMethodRef("Put");
                emit(ci);
                uint16_t discard = allocReg();
                emit({ROp::MovResult, discard});
            }
            return dictReg;
        }
        if (auto* x = dynamic_cast<const StructLitExpr*>(e)) return compileStructLit(x);
        if (auto* x = dynamic_cast<const LambdaExpr*>(e)) return compileLambda(x);
        if (auto* x = dynamic_cast<const CastExpr*>(e)) {
            uint16_t src = compileExpr(x->operand.get());
            uint16_t r = allocReg();
            emit({ROp::Cast, r, src, 0, 0, 0, 0xFFFFFFFFu, -1, typeDescriptor(x->targetType)});
            return r;
        }
        unsupported("this expression form", e->line);
    }

    // Bare instance-field access: `count` inside an instance method means
    // `this.count`. Returns true (and the declaring field's type descriptor)
    // if `name` is a non-static field of the current class or a base class.
    bool findBareInstanceField(const string& name, string& typeDesc) {
        if (curClassName_.empty() || curClassIsStatic_) return false;
        for (string cur = curClassName_; !cur.empty(); ) {
            auto cit = classes_.find(cur);
            if (cit == classes_.end()) break;
            auto it = cit->second.fieldTypeDesc.find(name);
            if (it != cit->second.fieldTypeDesc.end()) {
                bool isStatic = cit->second.fieldIsStatic.count(name) && cit->second.fieldIsStatic[name];
                if (isStatic) return false;
                typeDesc = it->second;
                return true;
            }
            cur = cit->second.baseClassName;
        }
        return false;
    }

    uint16_t compileVarRead(const VarExpr* x) {
        uint16_t r = lookupVar(x->name);
        if (r != 0xFFFFu) return r;
        if (!curClassName_.empty() && curClassIsStatic_) {
            auto& info = classes_[curClassName_];
            auto it = info.fieldTypeDesc.find(x->name);
            if (it != info.fieldTypeDesc.end()) {
                uint16_t dst = allocReg();
                emit({ROp::LdSFld, dst, 0, 0, 0, 0, cpFieldRef(info.classRef, x->name, it->second)});
                return dst;
            }
        }
        if (!curClassName_.empty()) {
            for (string cur = curClassName_; !cur.empty(); ) {
                auto cit = classes_.find(cur);
                if (cit == classes_.end()) break;
                auto it = cit->second.fieldTypeDesc.find(x->name);
                if (it != cit->second.fieldTypeDesc.end()
                    && cit->second.fieldIsStatic.count(x->name) && cit->second.fieldIsStatic[x->name]) {
                    uint16_t dst = allocReg();
                    emit({ROp::LdSFld, dst, 0, 0, 0, 0, cpFieldRef(cit->second.classRef, x->name, it->second)});
                    return dst;
                }
                cur = cit->second.baseClassName;
            }
        }
        {
            string fdesc;
            uint16_t thisReg = lookupVar("this");
            if (thisReg != 0xFFFFu && findBareInstanceField(x->name, fdesc)) {
                uint16_t dst = allocReg();
                emit({ROp::LdFld, dst, thisReg, 0, 0, 0, prog_.constPool.internFieldRef(x->name)});
                return dst;
            }
        }
        if (!curClassName_.empty()) {
            for (string cur = curClassName_; !cur.empty(); ) {
                auto cit = classes_.find(cur);
                if (cit == classes_.end()) break;
                if (cit->second.propAccessors.count(x->name)) {
                    bool isStaticProp = cit->second.propIsStatic.count(x->name) && cit->second.propIsStatic[x->name];
                    if (isStaticProp) {
                        emitCall(ROp::CallStatic, {}, cit->second.propAccessors[x->name].first);
                    } else {
                        uint16_t thisReg = lookupVar("this");
                        if (thisReg == 0xFFFFu)
                            throw runtime_error("RegIRGen: instance property '" + x->name
                                                + "' referenced with no 'this' (inside a static method?), line " + to_string(x->line));
                        emitCall(ROp::CallVirtual, {thisReg}, "get_" + x->name);
                    }
                    uint16_t dst = allocReg();
                    emit({ROp::MovResult, dst});
                    return dst;
                }
                cur = cit->second.baseClassName;
            }
        }
        throw runtime_error("RegIRGen: undeclared identifier '" + x->name + "', line " + to_string(x->line));
    }

    uint16_t compileUnary(const UnaryExpr* x) {
        if (x->op == TT::PlusPlus || x->op == TT::MinusMinus) {
            uint16_t r = compileExpr(x->right.get());
            emit({x->op == TT::PlusPlus ? ROp::Inc : ROp::Dec, r, r});
            writeback(x->right.get(), r);
            return r;
        }
        uint16_t r = compileExpr(x->right.get());
        uint16_t d = allocReg();
        if (x->op == TT::Minus) emit({ROp::Neg, d, r});
        else if (x->op == TT::Bang) emit({ROp::Not, d, r});
        else if (x->op == TT::Tilde) emit({ROp::BitNot, d, r});
        else throw runtime_error("RegIRGen: unknown unary operator, line " + to_string(x->line));
        return d;
    }

    ROp binOp(TT op) {
        switch (op) {
            case TT::Plus: return ROp::Add;   case TT::Minus: return ROp::Sub;
            case TT::Star: return ROp::Mul;   case TT::Slash: return ROp::Div;
            case TT::Percent: return ROp::Mod;
            case TT::EqEq: return ROp::CEq;   case TT::BangEq: return ROp::CNe;
            case TT::Lt: return ROp::CLt;     case TT::Le: return ROp::CLe;
            case TT::Gt: return ROp::CGt;     case TT::Ge: return ROp::CGe;
            case TT::AndAnd: return ROp::And; case TT::OrOr: return ROp::Or;
            case TT::Ampersand: return ROp::BitAnd;
            case TT::Pipe: return ROp::BitOr;
            case TT::Caret: return ROp::Xor;
            case TT::ShiftL: return ROp::Shl; case TT::ShiftR: return ROp::Shr;
            case TT::UShiftR: return ROp::UShr;
            default: throw runtime_error("RegIRGen: unknown binary operator");
        }
    }

    static string operatorMethodName(TT op) {
        switch (op) {
            case TT::Plus: return "operatorAdd";   case TT::Minus: return "operatorSub";
            case TT::Star: return "operatorMul";   case TT::Slash: return "operatorDiv";
            case TT::Percent: return "operatorMod";
            case TT::EqEq: return "operatorEq";    case TT::BangEq: return "operatorNe";
            case TT::Lt: return "operatorLt";      case TT::Le: return "operatorLe";
            case TT::Gt: return "operatorGt";      case TT::Ge: return "operatorGe";
            default: return "";
        }
    }

    uint16_t compileBinary(const BinaryExpr* x) {
        if (x->op == TT::AndAnd || x->op == TT::OrOr) {
            uint16_t lReg = compileExpr(x->l.get());
            uint16_t result = allocReg();
            string shortCircuitLbl = newLabel(), endLbl = newLabel();
            RInstr br; br.op = (x->op == TT::AndAnd) ? ROp::BrFalse : ROp::BrTrue;
            br.rs1 = lReg; br.label = shortCircuitLbl; emit(br);
            uint16_t rReg = compileExpr(x->r.get());
            emit({ROp::Mov, result, rReg});
            RInstr j; j.op = ROp::Jmp; j.label = endLbl; emit(j);
            placeLabel(shortCircuitLbl);
            emit({ROp::LdcBool, result, 0, 0, (x->op == TT::AndAnd) ? 0 : 1});
            placeLabel(endLbl);
            return result;
        }
        string opMethod = operatorMethodName(x->op);
        if (!opMethod.empty()) {
            string lt = exprClassType(x->l.get());
            string rt = exprClassType(x->r.get());
            string ct = !lt.empty() ? lt : rt;
            bool stringOperandMismatch = (ct == "String") && (lt != rt);
            if (!ct.empty() && !stringOperandMismatch) {
                auto cit = classes_.find(ct);
                if (cit != classes_.end() && cit->second.methodMap.count(opMethod)) {
                    uint16_t l = compileExpr(x->l.get());
                    uint16_t r = compileExpr(x->r.get());
                    emitCall(ROp::CallStatic, {l, r}, cit->second.methodMap[opMethod]);
                    uint16_t d = allocReg();
                    emit({ROp::MovResult, d});
                    return d;
                }
            }
        }
        if (x->op == TT::KwIn) {
            uint16_t needle = compileExpr(x->l.get());
            uint16_t haystack = compileExpr(x->r.get());
            uint16_t d = allocReg();
            emit({ROp::In, d, needle, haystack});
            return d;
        }
        uint16_t l = compileExpr(x->l.get());
        uint16_t r = compileExpr(x->r.get());
        uint16_t d = allocReg();
        emit({binOp(x->op), d, l, r});
        return d;
    }

    static const FieldExpr* findSafeNav(const Expr* e) {
        if (auto* fe = dynamic_cast<const FieldExpr*>(e))
            return fe->isSafeNav ? fe : findSafeNav(fe->obj.get());
        if (auto* ce = dynamic_cast<const CallExpr*>(e))
            return findSafeNav(ce->callee.get());
        if (auto* ie = dynamic_cast<const IndexExpr*>(e))
            return findSafeNav(ie->arr.get());
        if (auto* pe = dynamic_cast<const PostfixExpr*>(e))
            return findSafeNav(pe->target.get());
        return nullptr;
    }

    uint16_t compileNullCoalesce(const NullCoalesceExpr* x) {
        const FieldExpr* sn = findSafeNav(x->chain.get());
        if (!sn) throw runtime_error("RegIRGen: '?.' fallback with no safe-nav access, line " + to_string(x->line));

        uint16_t objReg = compileExpr(sn->obj.get());
        uint16_t nullReg = allocReg();
        emit({ROp::LdNull, nullReg});
        uint16_t isNullReg = allocReg();
        emit({ROp::CEq, isNullReg, objReg, nullReg});

        uint16_t result = allocReg();
        string fallbackLbl = newLabel(), endLbl = newLabel();
        RInstr bt; bt.op = ROp::BrTrue; bt.rs1 = isNullReg; bt.label = fallbackLbl; emit(bt);

        const Expr* prevSubNode = substituteNode_;
        uint16_t    prevSubReg  = substituteReg_;
        substituteNode_ = sn->obj.get();
        substituteReg_  = objReg;
        uint16_t chainVal = compileExpr(x->chain.get());
        substituteNode_ = prevSubNode;
        substituteReg_  = prevSubReg;
        emit({ROp::Mov, result, chainVal});
        RInstr j; j.op = ROp::Jmp; j.label = endLbl; emit(j);

        placeLabel(fallbackLbl);
        if (x->fallbackIsBlock) {
            fallbackCtxStack_.push_back({result, endLbl});
            for (auto& stmt : x->fallbackBlock) compileStmt(stmt.get());
            fallbackCtxStack_.pop_back();
        } else {
            uint16_t fv = compileExpr(x->fallbackExpr.get());
            emit({ROp::Mov, result, fv});
        }
        placeLabel(endLbl);
        return result;
    }

    uint16_t compileTernary(const TernaryExpr* x) {
        uint16_t c = compileExpr(x->cond.get());
        uint16_t result = allocReg();
        string elseLbl = newLabel(), endLbl = newLabel();
        RInstr bf; bf.op = ROp::BrFalse; bf.rs1 = c; bf.label = elseLbl; emit(bf);
        uint16_t tv = compileExpr(x->thenExpr.get());
        emit({ROp::Mov, result, tv});
        RInstr j; j.op = ROp::Jmp; j.label = endLbl; emit(j);
        placeLabel(elseLbl);
        uint16_t ev = compileExpr(x->elseExpr.get());
        emit({ROp::Mov, result, ev});
        placeLabel(endLbl);
        return result;
    }

    void writeback(const Expr* target, uint16_t valReg) {
        if (auto* ve = dynamic_cast<const VarExpr*>(target)) {
            uint16_t slot = lookupVar(ve->name);
            if (slot != 0xFFFFu) { if (slot != valReg) emit({ROp::Mov, slot, valReg}); return; }
            if (!curClassName_.empty() && curClassIsStatic_) {
                auto& info = classes_[curClassName_];
                auto it = info.fieldTypeDesc.find(ve->name);
                if (it != info.fieldTypeDesc.end()) {
                    emit({ROp::StSFld, 0, valReg, 0, 0, 0, cpFieldRef(info.classRef, ve->name, it->second)});
                    return;
                }
            }
            if (!curClassName_.empty()) {
                for (string cur = curClassName_; !cur.empty(); ) {
                    auto cit = classes_.find(cur);
                    if (cit == classes_.end()) break;
                    auto it = cit->second.fieldTypeDesc.find(ve->name);
                    if (it != cit->second.fieldTypeDesc.end()
                        && cit->second.fieldIsStatic.count(ve->name) && cit->second.fieldIsStatic[ve->name]) {
                        emit({ROp::StSFld, 0, valReg, 0, 0, 0, cpFieldRef(cit->second.classRef, ve->name, it->second)});
                        return;
                    }
                    cur = cit->second.baseClassName;
                }
            }
            {
                string fdesc;
                uint16_t thisReg = lookupVar("this");
                if (thisReg != 0xFFFFu && findBareInstanceField(ve->name, fdesc)) {
                    auto& cinfo = classes_[curClassName_];
                    string typeDesc = cinfo.fieldTypeDesc.count(ve->name) ? cinfo.fieldTypeDesc[ve->name] : "?";
                    emit({ROp::StFld, 0, thisReg, valReg, 0, 0, cpFieldRef(cinfo.classRef, ve->name, typeDesc)});
                    return;
                }
            }
            if (!curClassName_.empty()) {
                for (string cur = curClassName_; !cur.empty(); ) {
                    auto cit = classes_.find(cur);
                    if (cit == classes_.end()) break;
                    if (cit->second.propAccessors.count(ve->name)) {
                        bool isStaticProp = cit->second.propIsStatic.count(ve->name) && cit->second.propIsStatic[ve->name];
                        if (isStaticProp) {
                            emitCall(ROp::CallStatic, {valReg}, cit->second.propAccessors[ve->name].second);
                        } else {
                            uint16_t thisReg = lookupVar("this");
                            if (thisReg == 0xFFFFu)
                                throw runtime_error("RegIRGen: instance property '" + ve->name
                                                    + "' assigned with no 'this' (inside a static method?), line " + to_string(target->line));
                            emitCall(ROp::CallVirtual, {thisReg, valReg}, "set_" + ve->name);
                        }
                        return;
                    }
                    cur = cit->second.baseClassName;
                }
            }
            throw runtime_error("RegIRGen: undeclared identifier '" + ve->name + "' in assignment target");
        }
        if (auto* fe = dynamic_cast<const FieldExpr*>(target)) {
            string objType = exprClassType(fe->obj.get());
            if (!objType.empty() && findPropertyInChain(objType, fe->field)) {
                bool isStaticProp = false;
                string setRef = "set_" + fe->field;
                for (string cur = objType; !cur.empty(); ) {
                    auto cit = classes_.find(cur);
                    if (cit == classes_.end()) break;
                    if (cit->second.propAccessors.count(fe->field)) {
                        isStaticProp = cit->second.propIsStatic.count(fe->field) && cit->second.propIsStatic[fe->field];
                        if (isStaticProp) setRef = cit->second.propAccessors[fe->field].second;
                        break;
                    }
                    cur = cit->second.baseClassName;
                }
                uint16_t obj = compileExpr(fe->obj.get());
                if (isStaticProp) emitCall(ROp::CallStatic, {valReg}, setRef);
                else              emitCall(ROp::CallVirtual, {obj, valReg}, setRef);
                return;
            }
            if (auto* ve2 = dynamic_cast<const VarExpr*>(fe->obj.get())) {
                auto cit2 = classes_.find(ve2->name);
                if (cit2 != classes_.end() && lookupVar(ve2->name) == 0xFFFFu) {
                    auto fit = cit2->second.fieldTypeDesc.find(fe->field);
                    if (fit != cit2->second.fieldTypeDesc.end()
                        && cit2->second.fieldIsStatic.count(fe->field) && cit2->second.fieldIsStatic[fe->field]) {
                        emit({ROp::StSFld, 0, valReg, 0, 0, 0, cpFieldRef(cit2->second.classRef, fe->field, fit->second)});
                        return;
                    }
                    if (cit2->second.propAccessors.count(fe->field)
                        && cit2->second.propIsStatic.count(fe->field) && cit2->second.propIsStatic[fe->field]) {
                        emitCall(ROp::CallStatic, {valReg}, cit2->second.propAccessors[fe->field].second);
                        return;
                    }
                }
            }
            uint16_t obj = compileExpr(fe->obj.get());
            auto& info = classes_[curClassName_];
            string typeDesc = info.fieldTypeDesc.count(fe->field) ? info.fieldTypeDesc[fe->field] : "?";
            emit({ROp::StFld, 0, obj, valReg, 0, 0, cpFieldRef(info.classRef, fe->field, typeDesc)});
            return;
        }
        if (auto* ie = dynamic_cast<const IndexExpr*>(target)) {
            string ct = exprClassType(ie->arr.get());
            if (!ct.empty()) {
                for (string cur = ct; !cur.empty(); ) {
                    auto cit = classes_.find(cur);
                    if (cit == classes_.end()) break;
                    if (cit->second.methodMap.count("operatorIndexSet")) {
                        uint16_t obj = compileExpr(ie->arr.get());
                        uint16_t idx = compileExpr(ie->idx.get());
                        emitCall(ROp::CallVirtual, {obj, idx, valReg}, cit->second.methodMap.at("operatorIndexSet"));
                        return;
                    }
                    cur = cit->second.baseClassName;
                }
            }
            uint16_t arr = compileExpr(ie->arr.get());
            uint16_t idx = compileExpr(ie->idx.get());
            emit({ROp::StElem, arr, idx, valReg});
            return;
        }
        throw runtime_error("RegIRGen: invalid assignment target");
    }

    uint16_t compileAssign(const AssignExpr* x) {
        uint16_t rhs;
        if (x->op == TT::Eq) {
            rhs = compileValue(x->val.get());
        } else {
            ROp op;
            switch (x->op) {
                case TT::PlusEq: op = ROp::Add; break;  case TT::MinusEq: op = ROp::Sub; break;
                case TT::StarEq: op = ROp::Mul; break;  case TT::SlashEq: op = ROp::Div; break;
                case TT::PercentEq: op = ROp::Mod; break;
                default: op = ROp::Add;
            }
            if (auto* ve = dynamic_cast<const VarExpr*>(x->target.get())) {
                uint16_t slot = lookupVar(ve->name);
                if (slot != 0xFFFFu) {
                    uint16_t val = compileExpr(x->val.get());
                    emit({op, slot, slot, val});
                    return slot;
                }
            }
            uint16_t cur = compileExpr(x->target.get());
            uint16_t val = compileExpr(x->val.get());
            uint16_t d = allocReg();
            emit({op, d, cur, val});
            rhs = d;
        }
        writeback(x->target.get(), rhs);
        return rhs;
    }

    void compileExprDiscard(const Expr* e) {
        if (auto* p = dynamic_cast<const PostfixExpr*>(e)) {
            if (auto* ve = dynamic_cast<const VarExpr*>(p->target.get())) {
                uint16_t slot = lookupVar(ve->name);
                if (slot != 0xFFFFu) {
                    emit({p->op == TT::PlusPlus ? ROp::Inc : ROp::Dec, slot, slot});
                    return;
                }
            }
        }
        compileExpr(e);
    }

    uint16_t compilePostfix(const PostfixExpr* x) {
        if (auto* ve = dynamic_cast<const VarExpr*>(x->target.get())) {
            uint16_t slot = lookupVar(ve->name);
            if (slot != 0xFFFFu) {
                uint16_t saved = allocReg();
                emit({ROp::Mov, saved, slot});
                emit({x->op == TT::PlusPlus ? ROp::Inc : ROp::Dec, slot, slot});
                return saved;
            }
        }
        uint16_t old = compileExpr(x->target.get());
        uint16_t saved = allocReg();
        emit({ROp::Mov, saved, old});
        uint16_t nw = allocReg();
        emit({ROp::Mov, nw, old});
        emit({x->op == TT::PlusPlus ? ROp::Inc : ROp::Dec, nw, nw});
        writeback(x->target.get(), nw);
        return saved;
    }

    string tryResolveStaticClassPath(const Expr* e) {
        if (auto* ve = dynamic_cast<const VarExpr*>(e)) {
            if (classes_.count(ve->name) && lookupVar(ve->name) == 0xFFFFu) return ve->name;
            return "";
        }
        if (auto* fe = dynamic_cast<const FieldExpr*>(e)) {
            string base = tryResolveStaticClassPath(fe->obj.get());
            if (base.empty()) return "";
            string mangled = base + "$" + fe->field;
            if (classes_.count(mangled)) return mangled;
            return "";
        }
        return "";
    }

    void collectInlineCandidates(const Stmt* s) {
        auto* cls = dynamic_cast<const ClassDeclStmt*>(s);
        if (!cls) return;
        auto it = classes_.find(cls->name);
        if (it == classes_.end()) return;
        auto& info = it->second;
        for (auto& m : cls->members) {
            if (m.kind != ClassMember::Kind::Method || !m.method) continue;
            bool hasInline = false;
            for (auto& a : m.attrs) if (a.name == "inline") { hasInline = true; break; }
            if (!hasInline) continue;
            auto& fn = *m.method;
            if (fn.isNative || fn.body.size() != 1) continue;
            auto* ret = dynamic_cast<const ReturnStmt*>(fn.body[0].get());
            if (!ret || !ret->val) continue;
            auto ovIt = info.methodOverloads.find(fn.name);
            string mref = (ovIt != info.methodOverloads.end() && ovIt->second.count((int)fn.params.size()))
                          ? ovIt->second.at((int)fn.params.size())
                          : info.methodMap[fn.name];
            if (mref.empty()) continue;
            bool isStaticCtx = cls->isStaticClass || m.isStatic;
            inlineMethods_[mref] = { &fn.params, ret->val.get(), isStaticCtx };
        }
    }

    uint16_t tryInline(const string& mref, const vector<uint16_t>& argRegs, uint16_t thisReg) {
        auto it = inlineMethods_.find(mref);
        if (it == inlineMethods_.end()) return 0xFFFFu;
        if (inliningInProgress_.count(mref)) return 0xFFFFu;
        auto& cand = *it->second.params;
        if (cand.size() != argRegs.size()) return 0xFFFFu;

        inliningInProgress_.insert(mref);
        pushScope();
        if (!it->second.isStatic) {
            if (thisReg == 0xFFFFu) { popScope(); inliningInProgress_.erase(mref); return 0xFFFFu; }
            declareVar("this", thisReg);
        }
        for (size_t i = 0; i < cand.size(); ++i) declareVar(cand[i].name, argRegs[i]);
        uint16_t result = compileExpr(it->second.returnExpr);
        popScope();
        inliningInProgress_.erase(mref);
        return result;
    }

    uint16_t compileCall(const CallExpr* call) {
        if (auto* ve0 = dynamic_cast<const VarExpr*>(call->callee.get())) {
            if (ve0->name == "__gs_is_instance_of" && call->args.size() == 2) {
                uint16_t obj = compileExpr(call->args[0].get());
                auto* typeStr = dynamic_cast<const StrExpr*>(call->args[1].get());
                string targetType = typeStr ? typeStr->v : "";
                uint16_t r = allocReg();
                RInstr i; i.op = ROp::IsInst; i.rd = r; i.rs1 = obj; i.label = targetType;
                emit(i);
                return r;
            }
        }
        if (auto* ns = dynamic_cast<const NamespacedExpr*>(call->callee.get()))
            return compileCall(nullptr, ns, &call->args);
        if (auto* fe = dynamic_cast<const FieldExpr*>(call->callee.get())) {
            if (auto* ve0 = dynamic_cast<const VarExpr*>(fe->obj.get())) {
                static const unordered_set<string> builtinNamespaces = {"System", "String", "Math", "IO", "GC"};
                if (builtinNamespaces.count(ve0->name) && lookupVar(ve0->name) == 0xFFFFu) {
                    NamespacedExpr ns; ns.ns = ve0->name; ns.member = fe->field; ns.line = call->line;
                    return compileCall(nullptr, &ns, &call->args);
                }
            }
            if (auto* ve1 = dynamic_cast<const VarExpr*>(fe->obj.get())) {
                if (classes_.count(ve1->name) && lookupVar(ve1->name) == 0xFFFFu) {
                    for (string cur = ve1->name; !cur.empty(); ) {
                        auto cit = classes_.find(cur);
                        if (cit == classes_.end()) break;
                        if (cit->second.methodMap.count(fe->field)
                            && cit->second.methodIsStatic.count(fe->field) && cit->second.methodIsStatic[fe->field]) {
                            auto ro = resolveOverload(cit->second, fe->field, call->args, call->argNames);
                            if (!ro.exact) { cur = cit->second.baseClassName; continue; }
                            string mref = ro.ref;
                            vector<uint16_t> argRegs;
                            const vector<FuncStmt::Param>* pit2 = ro.params;
                            if (!pit2) {
                                auto pit = methodParamsByRef_.find(mref);
                                if (pit != methodParamsByRef_.end()) pit2 = pit->second;
                            }
                            if (pit2)
                                argRegs = resolveCallArgRegs(call->args, call->argNames, *pit2);
                            else
                                for (auto& a : call->args) argRegs.push_back(compileValue(a.get()));
                            { uint16_t inl = tryInline(mref, argRegs, 0xFFFFu); if (inl != 0xFFFFu) return inl; }
                            emitCall(ROp::CallStatic, argRegs, mref);
                            uint16_t r = allocReg();
                            emit({ROp::MovResult, r});
                            return r;
                        }
                        cur = cit->second.baseClassName;
                    }
                    throw runtime_error("RegIRGen: class '" + ve1->name
                        + "' has no static method '" + fe->field + "' matching this call's arguments"
                        + " (checked '" + ve1->name + "' and its base classes), line " + to_string(fe->line));
                }
            }
            if (dynamic_cast<const FieldExpr*>(fe->obj.get())) {
                string classPath = tryResolveStaticClassPath(fe->obj.get());
                if (!classPath.empty()) {
                    for (string cur = classPath; !cur.empty(); ) {
                        auto cit = classes_.find(cur);
                        if (cit == classes_.end()) break;
                        if (cit->second.methodMap.count(fe->field)
                            && cit->second.methodIsStatic.count(fe->field) && cit->second.methodIsStatic[fe->field]) {
                            auto ro = resolveOverload(cit->second, fe->field, call->args, call->argNames);
                            if (!ro.exact) { cur = cit->second.baseClassName; continue; }
                            string mref = ro.ref;
                            vector<uint16_t> argRegs;
                            const vector<FuncStmt::Param>* pit2 = ro.params;
                            if (!pit2) {
                                auto pit = methodParamsByRef_.find(mref);
                                if (pit != methodParamsByRef_.end()) pit2 = pit->second;
                            }
                            if (pit2)
                                argRegs = resolveCallArgRegs(call->args, call->argNames, *pit2);
                            else
                                for (auto& a : call->args) argRegs.push_back(compileValue(a.get()));
                            { uint16_t inl = tryInline(mref, argRegs, 0xFFFFu); if (inl != 0xFFFFu) return inl; }
                            emitCall(ROp::CallStatic, argRegs, mref);
                            uint16_t r = allocReg();
                            emit({ROp::MovResult, r});
                            return r;
                        }
                        cur = cit->second.baseClassName;
                    }
                    string displayPath = classPath;
                    for (auto& c : displayPath) if (c == '$') c = '.';
                    throw runtime_error("RegIRGen: class '" + displayPath
                        + "' has no static method '" + fe->field + "' matching this call's arguments"
                        + " (checked '" + displayPath + "' and its base classes), line " + to_string(fe->line));
                }
            }
            uint16_t obj = compileExpr(fe->obj.get());
            const vector<FuncStmt::Param>* params = nullptr;
            string objType = exprClassType(fe->obj.get());
            const vector<FuncStmt::Param>* fallbackParams = nullptr;
            for (string cur = objType; !cur.empty(); ) {
                auto cit = classes_.find(cur);
                if (cit == classes_.end()) break;
                if (cit->second.methodMap.count(fe->field)) {
                    auto ro = resolveOverload(cit->second, fe->field, call->args, call->argNames);
                    if (ro.exact) { params = ro.params; break; }
                    if (!fallbackParams) {
                        if (ro.params) fallbackParams = ro.params;
                        else {
                            auto pit = methodParamsByRef_.find(cit->second.methodMap[fe->field]);
                            if (pit != methodParamsByRef_.end()) fallbackParams = pit->second;
                        }
                    }
                }
                cur = cit->second.baseClassName;
            }
            if (!params) params = fallbackParams;
            vector<uint16_t> argRegs{obj};
            if (params) {
                auto resolved = resolveCallArgRegs(call->args, call->argNames, *params);
                argRegs.insert(argRegs.end(), resolved.begin(), resolved.end());
            } else {
                for (auto& a : call->args) argRegs.push_back(compileValue(a.get()));
            }
            string mref = fe->field;
            RInstr i; i.op = ROp::CallVirtual;
            i.callArgs = argRegs;
            i.immInt = (int64_t)argRegs.size();
            i.cpIndex = prog_.constPool.internMethodRef(mref);
            emit(i);
            uint16_t r = allocReg();
            emit({ROp::MovResult, r});
            return r;
        }
        if (auto* ve = dynamic_cast<const VarExpr*>(call->callee.get())) {
            uint16_t localReg = lookupVar(ve->name);
            if (localReg != 0xFFFFu) {
                vector<uint16_t> argRegs{localReg};
                for (auto& a : call->args) argRegs.push_back(compileValue(a.get()));
                RInstr i; i.op = ROp::CallCallable;
                i.callArgs = argRegs;
                i.immInt = (int64_t)argRegs.size();
                emit(i);
                uint16_t r = allocReg();
                emit({ROp::MovResult, r});
                return r;
            }
            // Bare call `foo(...)`: look in the current class first, then up the
            // base-class chain, so inherited methods can be called without `this.`.
            string bareOwner;
            if (!curClassName_.empty()) {
                for (string cur = curClassName_; !cur.empty(); ) {
                    auto cit = classes_.find(cur);
                    if (cit == classes_.end()) break;
                    if (cit->second.methodMap.count(ve->name)) { bareOwner = cur; break; }
                    cur = cit->second.baseClassName;
                }
            }
            if (!bareOwner.empty()) {
                auto ro = resolveOverload(classes_[bareOwner], ve->name, call->args, call->argNames);
                string mref = !ro.ref.empty() ? ro.ref : classes_[bareOwner].methodMap[ve->name];
                bool targetIsStatic = classes_[bareOwner].methodIsStatic[ve->name];
                const vector<FuncStmt::Param>* params = ro.params;
                if (!params) {
                    auto pit = methodParamsByRef_.find(mref);
                    if (pit != methodParamsByRef_.end()) params = pit->second;
                }
                if (targetIsStatic) {
                    vector<uint16_t> argRegs;
                    if (params)
                        argRegs = resolveCallArgRegs(call->args, call->argNames, *params);
                    else
                        for (auto& a : call->args) argRegs.push_back(compileValue(a.get()));
                    { uint16_t inl = tryInline(mref, argRegs, 0xFFFFu); if (inl != 0xFFFFu) return inl; }
                    emitCall(ROp::CallStatic, argRegs, mref);
                } else {
                    uint16_t thisReg = lookupVar("this");
                    if (thisReg == 0xFFFFu)
                        throw runtime_error("RegIRGen: implicit call to instance method '" + ve->name
                                            + "' requires 'this', but the calling method has none");
                    vector<uint16_t> plainArgRegs;
                    if (params)
                        plainArgRegs = resolveCallArgRegs(call->args, call->argNames, *params);
                    else
                        for (auto& a : call->args) plainArgRegs.push_back(compileValue(a.get()));
                    { uint16_t inl = tryInline(mref, plainArgRegs, thisReg); if (inl != 0xFFFFu) return inl; }
                    vector<uint16_t> argRegs{thisReg};
                    argRegs.insert(argRegs.end(), plainArgRegs.begin(), plainArgRegs.end());
                    RInstr i; i.op = ROp::CallVirtual; i.callArgs = argRegs;
                    i.immInt = (int64_t)argRegs.size();
                    i.cpIndex = prog_.constPool.internMethodRef(mref);
                    emit(i);
                }
                uint16_t r = allocReg();
                emit({ROp::MovResult, r});
                return r;
            }
            if (importSystem_ && systemBuiltinNames().count(ve->name)) {
                NamespacedExpr sysExpr; sysExpr.ns = "System"; sysExpr.member = ve->name; sysExpr.line = call->line;
                return compileCall(nullptr, &sysExpr, &call->args);
            }
            for (auto& alias : wildcardUsedAliases_) {
                string real = resolveClassAlias(alias);
                auto cit = classes_.find(real);
                if (cit == classes_.end()) continue;
                if (cit->second.methodMap.count(ve->name)
                    && cit->second.methodIsStatic.count(ve->name) && cit->second.methodIsStatic[ve->name]) {
                    NamespacedExpr aliasExpr; aliasExpr.ns = alias; aliasExpr.member = ve->name; aliasExpr.line = call->line;
                    return compileCall(nullptr, &aliasExpr, &call->args);
                }
            }
            vector<uint16_t> argRegs;
            for (auto& a : call->args) argRegs.push_back(compileValue(a.get()));
            vector<string> argDescs(argRegs.size(), "?");
            string mref = ve->name + "(";
            for (auto& d : argDescs) mref += d;
            mref += ")?";
            emitCall(ROp::CallStatic, argRegs, mref);
            uint16_t r = allocReg();
            emit({ROp::MovResult, r});
            return r;
        }
        unsupported("this call form", call->line);
    }

    string builtinReturnType(const string& ns, const string& member) {
        if (ns == "System") {
            if (member == "Println" || member == "Print") return "V";
            if (member == "TimeMilli") return "J";
            if (member == "Input") return classes_.count("String") ? mangleNamespaceClass("System", "String") : "?";
            if (member == "load") return "Z";
            if (member == "HashOf") return "I";
        }
        if (ns == "Math") {
            if (member == "PI" || member == "E") return "D";
            if (member == "Sqrt" || member == "Floor" || member == "Ceil"
                || member == "Abs" || member == "Pow"
                || member == "Sin" || member == "Cos" || member == "Tan"
                || member == "Asin" || member == "Acos" || member == "Atan" || member == "Atan2"
                || member == "Log" || member == "Log10" || member == "Log2" || member == "Exp"
                || member == "Round" || member == "Sign" || member == "Min" || member == "Max"
                || member == "Clamp" || member == "ToRadians" || member == "ToDegrees"
                || member == "Cbrt" || member == "Hypot") return "D";
        }
        return "?";
    }

    uint16_t compileCall(std::nullptr_t, const NamespacedExpr* ns, const vector<unique_ptr<Expr>>* args) {
        string realNs = resolveClassAlias(ns->ns);
        if ((realNs == "String" || realNs == "string") && !classes_.count("String"))
            throw runtime_error("RegIRGen: Method not found String." + ns->member + " (line " + to_string(ns->line) + ")");
        vector<uint16_t> argRegs;
        vector<string> argNamesEmpty;
        string classRef;
        string methodRef;
        auto it = classes_.find(realNs);
        if (it != classes_.end() && it->second.methodMap.count(ns->member)) {
            const vector<FuncStmt::Param>* params = nullptr;
            if (args) {
                auto ro = resolveOverload(it->second, ns->member, *args, argNamesEmpty);
                methodRef = !ro.ref.empty() ? ro.ref : it->second.methodMap[ns->member];
                params = ro.params;
            } else {
                methodRef = it->second.methodMap[ns->member];
            }
            if (!params) {
                auto pit = methodParamsByRef_.find(methodRef);
                if (pit != methodParamsByRef_.end()) params = pit->second;
            }
            if (args) {
                if (params) argRegs = resolveCallArgRegs(*args, argNamesEmpty, *params);
                else for (auto& a : *args) argRegs.push_back(compileValue(a.get()));
            }
        } else {
            if (args) for (auto& a : *args) argRegs.push_back(compileValue(a.get()));
            classRef = mangleNamespaceClass("", realNs);
            vector<string> argDescs;
            argDescs.reserve(argRegs.size());
            if (args) for (auto& a : *args) argDescs.push_back(exprTypeDescriptor(a.get()));
            string retDesc = builtinReturnType(realNs, ns->member);
            methodRef = mangleMethodRef(classRef, ns->member, argDescs, retDesc);
        }
        emitCall(ROp::CallStatic, argRegs, methodRef);
        uint16_t r = allocReg();
        emit({ROp::MovResult, r});
        return r;
    }

    string exprTypeDescriptor(const Expr* e) {
        if (auto* n = dynamic_cast<const NumExpr*>(e)) {
            if (n->isFloatLiteral) return "D";
            if (n->v == (int64_t)n->v && n->v >= (double)INT32_MIN && n->v <= (double)INT32_MAX) return "I";
            return "J";
        }
        const string stringDesc = "T";
        if (dynamic_cast<const StrExpr*>(e)) return stringDesc;
        if (dynamic_cast<const BoolExpr*>(e)) return "Z";
        if (dynamic_cast<const NullExpr*>(e) || dynamic_cast<const NullptrExpr*>(e)) return "?";
        if (auto* be = dynamic_cast<const BinaryExpr*>(e)) {
            if (be->op == TT::Plus) {
                if (exprTypeDescriptor(be->l.get()) == stringDesc) return stringDesc;
                if (exprTypeDescriptor(be->r.get()) == stringDesc) return stringDesc;
            }
        }
        string ct = exprClassType(e);
        if (!ct.empty()) {
            auto cit = classes_.find(ct);
            if (cit != classes_.end()) return cit->second.classRef;
        }
        return "?";
    }

    // `Enemy[] xs` / `for (Enemy x in xs)`: remember that xs holds Enemy objects (key "[]xs"), so
    // `xs[i].Hp` (property sugar, bare calls...) can resolve the element's class.
    void noteArrayElemType(const string& var, const string& typeAnnot) {
        if (typeAnnot.size() > 2 && typeAnnot.compare(typeAnnot.size() - 2, 2, "[]") == 0) {
            string elem = typeAnnot.substr(0, typeAnnot.size() - 2);
            if (classes_.count(elem)) varClassType_["[]" + var] = elem;
        }
    }

    // class name of a method ref's return type, only if that class is a struct ("" otherwise)
    string structReturnClass(const string& methodRef) {
        size_t p = methodRef.rfind(')');
        if (p == string::npos) return "";
        string cn = classNameFromTypeDescriptor(methodRef.substr(p + 1));
        auto it = classes_.find(cn);
        return (it != classes_.end() && it->second.isStruct) ? cn : "";
    }

    // class name of a method ref's return type when it is a struct OR a NATIVE class ("" otherwise). A script class result keeps
    // the dynamic dispatch it always had; a native class result (Transform, Node3D, Camera3D ...) must be typed so that a
    // property read on it (`GetTransform().Position`, `Scene.Player().Transform`) compiles to the getter call.
    // ENGINE PATCH: set only while compileForEach resolves its iterable, so `for (T x in Type.Method())` sees the List/Iterable
    // class a script method returns (typedReturnClass is otherwise limited to struct/native results).
    bool allowRefReturn_ = false;
    string typedReturnClass(const string& methodRef) {
        size_t p = methodRef.rfind(')');
        if (p == string::npos) return "";
        string cn = classNameFromTypeDescriptor(methodRef.substr(p + 1));
        auto it = classes_.find(cn);
        return (it != classes_.end() && (it->second.isStruct || it->second.isNative || allowRefReturn_)) ? cn : "";
    }

    string exprClassType(const Expr* e) {
        if (dynamic_cast<const ThisExpr*>(e)) return curClassName_;
        if (auto* ie = dynamic_cast<const IndexExpr*>(e)) {
            if (auto* av = dynamic_cast<const VarExpr*>(ie->arr.get())) {
                auto it = varClassType_.find("[]" + av->name);
                if (it != varClassType_.end()) return it->second;
                // an ARRAY FIELD of this class (or a base): `slotName[i].Text`, `pool[i].Active` - the element class
                if (lookupVar(av->name) == 0xFFFFu) {
                    for (string cur = curClassName_; !cur.empty(); ) {
                        auto cit = classes_.find(cur);
                        if (cit == classes_.end()) break;
                        auto fd = cit->second.fieldTypeDesc.find(av->name);
                        if (fd != cit->second.fieldTypeDesc.end()) {
                            if (fd->second.size() > 1 && fd->second[0] == '[') return classNameFromTypeDescriptor(fd->second.substr(1));
                            break;
                        }
                        cur = cit->second.baseClassName;
                    }
                }
            }
        }
        if (dynamic_cast<const StrExpr*>(e)) return classes_.count("String") ? "String" : "";
        if (auto* ve = dynamic_cast<const VarExpr*>(e)) {
            auto it = varClassType_.find(ve->name);
            if (it != varClassType_.end()) return it->second;
            if (lookupVar(ve->name) == 0xFFFFu) {                        // not a local: a field of this class (or a base)
                for (string cur = curClassName_; !cur.empty(); ) {
                    auto cit = classes_.find(cur);
                    if (cit == classes_.end()) break;
                    auto fit = cit->second.fieldClassType.find(ve->name);
                    if (fit != cit->second.fieldClassType.end() && !fit->second.empty()) return fit->second;
                    // a PROPERTY of this class or a base (`transform`, `Node` of a NodeScript): its declared type. Without this
                    // `transform.Position` was compiled as a field read on a native object and failed at run time.
                    auto pit = cit->second.propClassType.find(ve->name);
                    if (pit != cit->second.propClassType.end() && !pit->second.empty()) return pit->second;
                    cur = cit->second.baseClassName;
                }
            }
        }
        // ENGINE PATCH: struct-valued expressions that are neither a variable nor a field: `a + b * 2.0f` (an operator whose result
        // is a struct) and `obj.Make()` / `Vector3.Lerp(a, b, t)` (a call that returns a struct). Without a class type the NEXT
        // operator (`m.Step() + Vector3.Up`) compiled as a plain number add and failed at run time. Limited to STRUCT results, so
        // nothing about class (reference) dispatch changes.
        if (auto* be = dynamic_cast<const BinaryExpr*>(e)) {
            string opm = operatorMethodName(be->op);
            if (!opm.empty() && be->op != TT::EqEq && be->op != TT::BangEq && be->op != TT::Lt && be->op != TT::Le
                && be->op != TT::Gt && be->op != TT::Ge) {
                string lt = exprClassType(be->l.get());
                string ct = !lt.empty() ? lt : exprClassType(be->r.get());
                auto cit = classes_.find(ct);
                if (cit != classes_.end() && cit->second.isStruct) {
                    auto mit = cit->second.methodMap.find(opm);
                    if (mit != cit->second.methodMap.end()) return structReturnClass(mit->second);
                }
            }
        }
        if (auto* ce = dynamic_cast<const CallExpr*>(e)) {
            if (auto* cf = dynamic_cast<const FieldExpr*>(ce->callee.get())) {
                string owner = exprClassType(cf->obj.get());
                if (owner.empty())
                    if (auto* tv = dynamic_cast<const VarExpr*>(cf->obj.get()))
                        if (lookupVar(tv->name) == 0xFFFFu && classes_.count(tv->name)) owner = tv->name;
                for (string cur = owner; !cur.empty(); ) {
                    auto cit = classes_.find(cur);
                    if (cit == classes_.end()) break;
                    auto ov = cit->second.methodOverloads.find(cf->field);
                    if (ov != cit->second.methodOverloads.end()) {
                        auto byN = ov->second.find((int)ce->args.size());
                        if (byN != ov->second.end()) return typedReturnClass(byN->second);
                        break;
                    }
                    cur = cit->second.baseClassName;
                }
            }
            // a call of a method of this class / a base: `GetTransform().Position`
            else if (auto* cv = dynamic_cast<const VarExpr*>(ce->callee.get())) {
                if (lookupVar(cv->name) == 0xFFFFu) {
                    for (string cur = curClassName_; !cur.empty(); ) {
                        auto cit = classes_.find(cur);
                        if (cit == classes_.end()) break;
                        auto ov = cit->second.methodOverloads.find(cv->name);
                        if (ov != cit->second.methodOverloads.end()) {
                            auto byN = ov->second.find((int)ce->args.size());
                            if (byN != ov->second.end()) return typedReturnClass(byN->second);
                            break;
                        }
                        cur = cit->second.baseClassName;
                    }
                }
            }
        }
        if (auto* fe = dynamic_cast<const FieldExpr*>(e)) {
            string ownerType = exprClassType(fe->obj.get());
            // ENGINE PATCH: `Vector3.Up` - the receiver is a TYPE name, not a value: look the member up in that class
            if (ownerType.empty())
                if (auto* tv = dynamic_cast<const VarExpr*>(fe->obj.get()))
                    if (lookupVar(tv->name) == 0xFFFFu && classes_.count(tv->name)) ownerType = tv->name;
            if (!ownerType.empty()) {
                for (string cur = ownerType; !cur.empty(); ) {
                    auto cit = classes_.find(cur);
                    if (cit == classes_.end()) break;
                    auto fit = cit->second.fieldClassType.find(fe->field);
                    if (fit != cit->second.fieldClassType.end() && !fit->second.empty())
                        return fit->second;
                    auto pit = cit->second.propClassType.find(fe->field);      // a property: its declared type
                    if (pit != cit->second.propClassType.end() && !pit->second.empty())
                        return pit->second;
                    cur = cit->second.baseClassName;
                }
            }
        }
        return "";
    }

    bool findPropertyInChain(const string& className, const string& propName) {
        unordered_set<string> seen;
        for (string c = className; !c.empty() && !seen.count(c); ) {
            seen.insert(c);
            auto cit = classes_.find(c);
            if (cit == classes_.end()) break;
            if (cit->second.propAccessors.count(propName)) return true;
            c = cit->second.baseClassName;
        }
        return false;
    }

    uint16_t compileFieldGet(const FieldExpr* x) {
        if (auto* ve = dynamic_cast<const VarExpr*>(x->obj.get())) {
            auto eit = enums_.find(ve->name);
            if (eit != enums_.end()) {
                auto mit = eit->second.find(x->field);
                if (mit == eit->second.end())
                    throw runtime_error("RegIRGen: enum '" + ve->name + "' has no member '"
                                         + x->field + "', line " + to_string(x->line));
                uint16_t r = allocReg();
                emit({ROp::LdcInt, r, 0, 0, mit->second});
                return r;
            }
        }
        if (auto* ve0 = dynamic_cast<const VarExpr*>(x->obj.get())) {
            auto neit = nativeEnums_.find(ve0->name);
            if (neit != nativeEnums_.end()) {
                if (!neit->second.count(x->field))
                    throw runtime_error("RegIRGen: native enum '" + ve0->name + "' has no member '"
                                         + x->field + "', line " + to_string(x->line));
                string classRef = mangleNamespaceClass("", ve0->name);
                emitCall(ROp::CallStatic, {}, mangleMethodRef(classRef, x->field, {}, "?"));
                uint16_t r = allocReg();
                emit({ROp::MovResult, r});
                return r;
            }
        }
        string objType = exprClassType(x->obj.get());
        if (!objType.empty() && findPropertyInChain(objType, x->field)) {
            bool isStaticProp = false;
            string getRef = "get_" + x->field;
            for (string cur = objType; !cur.empty(); ) {
                auto cit = classes_.find(cur);
                if (cit == classes_.end()) break;
                if (cit->second.propAccessors.count(x->field)) {
                    isStaticProp = cit->second.propIsStatic.count(x->field) && cit->second.propIsStatic[x->field];
                    if (isStaticProp) getRef = cit->second.propAccessors[x->field].first;
                    break;
                }
                cur = cit->second.baseClassName;
            }
            uint16_t obj = compileExpr(x->obj.get());
            if (isStaticProp) emitCall(ROp::CallStatic, {}, getRef);
            else              emitCall(ROp::CallVirtual, {obj}, getRef);
            uint16_t r = allocReg();
            emit({ROp::MovResult, r});
            return r;
        }
        if (auto* ve2 = dynamic_cast<const VarExpr*>(x->obj.get())) {
            auto cit2 = classes_.find(ve2->name);
            if (cit2 != classes_.end() && lookupVar(ve2->name) == 0xFFFFu) {
                auto fit = cit2->second.fieldTypeDesc.find(x->field);
                if (fit != cit2->second.fieldTypeDesc.end()
                    && cit2->second.fieldIsStatic.count(x->field) && cit2->second.fieldIsStatic[x->field]) {
                    uint16_t r = allocReg();
                    emit({ROp::LdSFld, r, 0, 0, 0, 0, cpFieldRef(cit2->second.classRef, x->field, fit->second)});
                    return r;
                }
                if (cit2->second.isNative
                    && !cit2->second.fieldTypeDesc.count(x->field)
                    && !cit2->second.methodMap.count(x->field)) {
                    emitCall(ROp::CallStatic, {}, mangleMethodRef(cit2->second.classRef, x->field, {}, "?"));
                    uint16_t r = allocReg();
                    emit({ROp::MovResult, r});
                    return r;
                }
                if (cit2->second.propAccessors.count(x->field)
                    && cit2->second.propIsStatic.count(x->field) && cit2->second.propIsStatic[x->field]) {
                    emitCall(ROp::CallStatic, {}, cit2->second.propAccessors[x->field].first);
                    uint16_t r = allocReg();
                    emit({ROp::MovResult, r});
                    return r;
                }
            }
        }
        if (auto* fe2 = dynamic_cast<const FieldExpr*>(x->obj.get())) {
            string classPath = tryResolveStaticClassPath(fe2);
            if (!classPath.empty()) {
                auto cit3 = classes_.find(classPath);
                if (cit3 != classes_.end()) {
                    auto fit = cit3->second.fieldTypeDesc.find(x->field);
                    if (fit != cit3->second.fieldTypeDesc.end()
                        && cit3->second.fieldIsStatic.count(x->field) && cit3->second.fieldIsStatic[x->field]) {
                        uint16_t r = allocReg();
                        emit({ROp::LdSFld, r, 0, 0, 0, 0, cpFieldRef(cit3->second.classRef, x->field, fit->second)});
                        return r;
                    }
                    if (cit3->second.propAccessors.count(x->field)
                        && cit3->second.propIsStatic.count(x->field) && cit3->second.propIsStatic[x->field]) {
                        emitCall(ROp::CallStatic, {}, cit3->second.propAccessors[x->field].first);
                        uint16_t r = allocReg();
                        emit({ROp::MovResult, r});
                        return r;
                    }
                }
            }
        }
        uint16_t obj = compileExpr(x->obj.get());
        uint16_t r = allocReg();
        emit({ROp::LdFld, r, obj, 0, 0, 0, prog_.constPool.internFieldRef(x->field)});
        return r;
    }

    uint16_t compileIndexGet(const IndexExpr* x) {
        string ct = exprClassType(x->arr.get());
        if (!ct.empty()) {
            for (string cur = ct; !cur.empty(); ) {
                auto cit = classes_.find(cur);
                if (cit == classes_.end()) break;
                if (cit->second.methodMap.count("operatorIndexGet")) {
                    uint16_t obj = compileExpr(x->arr.get());
                    uint16_t idx = compileExpr(x->idx.get());
                    emitCall(ROp::CallVirtual, {obj, idx}, cit->second.methodMap.at("operatorIndexGet"));
                    uint16_t r = allocReg();
                    emit({ROp::MovResult, r});
                    return r;
                }
                cur = cit->second.baseClassName;
            }
        }
        uint16_t arr = compileExpr(x->arr.get());
        uint16_t idx = compileExpr(x->idx.get());
        uint16_t r = allocReg();
        emit({ROp::LdElem, r, arr, idx});
        return r;
    }

    uint16_t compileNew(const NewExpr* x) {
        string classRef = mangleNamespaceClass("", x->typeName);
        auto cit = classes_.find(x->typeName);
        if (cit == classes_.end())
            throw runtime_error("RegIRGen: Type not found " + x->typeName);
        uint16_t r = allocReg();
        emit({ROp::NewObj, r, 0, 0, 0, 0, prog_.constPool.internClassRef(classRef)});

        bool hasNamed = false;
        for (auto& n : x->argNames) if (!n.empty()) hasNamed = true;
        string ctorRef;
        const vector<FuncStmt::Param>* params = nullptr;
        auto ait = cit->second.ctorByArity.find((int)x->args.size());
        if (!hasNamed && ait != cit->second.ctorByArity.end()) {
            ctorRef = ait->second;
            auto pit = methodParamsByRef_.find(ctorRef);
            if (pit != methodParamsByRef_.end()) params = pit->second;
        } else {
            for (auto& kv : cit->second.ctorByArity) {
                auto pit = methodParamsByRef_.find(kv.second);
                if (pit == methodParamsByRef_.end()) continue;
                if (callCanTarget(*pit->second, x->args, x->argNames)) {
                    ctorRef = kv.second;
                    params = pit->second;
                    break;
                }
            }
        }
        vector<uint16_t> argRegs{r};
        if (params) {
            auto resolved = resolveCallArgRegs(x->args, x->argNames, *params);
            argRegs.insert(argRegs.end(), resolved.begin(), resolved.end());
        } else {
            if (hasNamed)
                throw runtime_error("RegIRGen: no constructor of '" + x->typeName + "' matches this named-argument call");
            for (auto& a : x->args) argRegs.push_back(compileValue(a.get()));
            if (ctorRef.empty()) {
                vector<string> argDescs(x->args.size(), "?");
                ctorRef = mangleMethodRef(classRef, ".ctor", argDescs, "V");
            }
        }
        emitCall(ROp::CallDirect, argRegs, ctorRef);
        return r;
    }

    uint16_t compileNewArray(const NewArrayExpr* x) {
        uint16_t lenReg = compileExpr(x->size.get());
        uint16_t r = allocReg();
        string elemDesc = typeDescriptor(x->elemType);
        emit({ROp::NewArr, r, lenReg, 0, 0, 0, prog_.constPool.internTypeRef(elemDesc)});
        if (isStructType(x->elemType)) {                    // elements of a struct array are zero structs, not null
            StrExpr nm; nm.v = x->elemType; nm.line = x->line;
            uint16_t nameReg = compileExpr(&nm);
            emitCall(ROp::CallStatic, {r, nameReg}, mangleMethodRef(mangleNamespaceClass("", "System"), "__FillStructs", {"?", "T"}, "V"));
        }
        return r;
    }

    uint16_t compileArrLit(const ArrLitExpr* x) {
        uint16_t r = allocReg();
        uint16_t lenReg = allocReg();
        emit({ROp::LdcInt, lenReg, 0, 0, (int64_t)x->elems.size()});
        emit({ROp::NewArr, r, lenReg, 0, 0, 0, prog_.constPool.internTypeRef("?")});
        for (size_t i = 0; i < x->elems.size(); ++i) {
            uint16_t valReg = compileExpr(x->elems[i].get());
            uint16_t idxReg = allocReg();
            emit({ROp::LdcInt, idxReg, 0, 0, (int64_t)i});
            emit({ROp::StElem, r, idxReg, valReg});
        }
        return r;
    }

    int lambdaCounter_ = 0;

    void collectVarRefsExpr(const Expr* e, std::set<string>& out) {
        if (!e) return;
        if (auto* x = dynamic_cast<const VarExpr*>(e)) { out.insert(x->name); return; }
        if (auto* x = dynamic_cast<const UnaryExpr*>(e)) { collectVarRefsExpr(x->right.get(), out); return; }
        if (auto* x = dynamic_cast<const BinaryExpr*>(e)) { collectVarRefsExpr(x->l.get(), out); collectVarRefsExpr(x->r.get(), out); return; }
        if (auto* x = dynamic_cast<const AssignExpr*>(e)) { collectVarRefsExpr(x->target.get(), out); collectVarRefsExpr(x->val.get(), out); return; }
        if (auto* x = dynamic_cast<const PostfixExpr*>(e)) { collectVarRefsExpr(x->target.get(), out); return; }
        if (auto* x = dynamic_cast<const TernaryExpr*>(e)) {
            collectVarRefsExpr(x->cond.get(), out); collectVarRefsExpr(x->thenExpr.get(), out); collectVarRefsExpr(x->elseExpr.get(), out); return;
        }
        if (auto* x = dynamic_cast<const CallExpr*>(e)) {
            collectVarRefsExpr(x->callee.get(), out);
            for (auto& a : x->args) collectVarRefsExpr(a.get(), out);
            return;
        }
        if (auto* x = dynamic_cast<const FieldExpr*>(e)) { collectVarRefsExpr(x->obj.get(), out); return; }
        if (auto* x = dynamic_cast<const IndexExpr*>(e)) { collectVarRefsExpr(x->arr.get(), out); collectVarRefsExpr(x->idx.get(), out); return; }
        if (auto* x = dynamic_cast<const NewExpr*>(e)) { for (auto& a : x->args) collectVarRefsExpr(a.get(), out); return; }
        if (auto* x = dynamic_cast<const NewArrayExpr*>(e)) { collectVarRefsExpr(x->size.get(), out); return; }
        if (auto* x = dynamic_cast<const CastExpr*>(e)) { collectVarRefsExpr(x->operand.get(), out); return; }
        if (auto* x = dynamic_cast<const LambdaExpr*>(e)) {
            collectVarRefsExpr(x->exprBody.get(), out);
            for (auto& s : x->blockBody) collectVarRefsStmt(s.get(), out);
        }
    }

    void collectVarRefsStmt(const Stmt* s, std::set<string>& out) {
        if (!s) return;
        if (auto* x = dynamic_cast<const ExprStmt*>(s)) { collectVarRefsExpr(x->expr.get(), out); return; }
        if (auto* x = dynamic_cast<const VarStmt*>(s)) { collectVarRefsExpr(x->init.get(), out); return; }
        if (auto* x = dynamic_cast<const BlockStmt*>(s)) { for (auto& st : x->body) collectVarRefsStmt(st.get(), out); return; }
        if (auto* x = dynamic_cast<const IfStmt*>(s)) {
            collectVarRefsExpr(x->cond.get(), out); collectVarRefsStmt(x->then_.get(), out); collectVarRefsStmt(x->else_.get(), out); return;
        }
        if (auto* x = dynamic_cast<const WhileStmt*>(s)) { collectVarRefsExpr(x->cond.get(), out); collectVarRefsStmt(x->body.get(), out); return; }
        if (auto* x = dynamic_cast<const ForStmt*>(s)) {
            collectVarRefsStmt(x->init.get(), out); collectVarRefsExpr(x->cond.get(), out);
            collectVarRefsExpr(x->incr.get(), out); collectVarRefsStmt(x->body.get(), out); return;
        }
        if (auto* x = dynamic_cast<const ReturnStmt*>(s)) { collectVarRefsExpr(x->val.get(), out); return; }
    }

    void collectLocalDecls(const Stmt* s, std::set<string>& out) {
        if (!s) return;
        if (auto* x = dynamic_cast<const VarStmt*>(s)) { out.insert(x->name); return; }
        if (auto* x = dynamic_cast<const BlockStmt*>(s)) { for (auto& st : x->body) collectLocalDecls(st.get(), out); return; }
        if (auto* x = dynamic_cast<const IfStmt*>(s)) { collectLocalDecls(x->then_.get(), out); collectLocalDecls(x->else_.get(), out); return; }
        if (auto* x = dynamic_cast<const WhileStmt*>(s)) { collectLocalDecls(x->body.get(), out); return; }
        if (auto* x = dynamic_cast<const ForStmt*>(s)) { collectLocalDecls(x->init.get(), out); collectLocalDecls(x->body.get(), out); return; }
    }

    uint16_t compileLambda(const LambdaExpr* lam) {
        std::set<string> referenced, declared, paramNames;
        if (lam->exprBody) collectVarRefsExpr(lam->exprBody.get(), referenced);
        for (auto& s : lam->blockBody) { collectVarRefsStmt(s.get(), referenced); collectLocalDecls(s.get(), declared); }
        for (auto& p : lam->params) paramNames.insert(p.name);

        vector<string> captured;
        for (auto& name : referenced) {
            if (paramNames.count(name) || declared.count(name)) continue;
            if (lookupVar(name) == 0xFFFFu) continue;
            captured.push_back(name);
        }
        std::sort(captured.begin(), captured.end());

        vector<uint16_t> captureRegsInEnclosingFn;
        for (auto& name : captured) captureRegsInEnclosingFn.push_back(lookupVar(name));

        RFuncBC* savedFn = curFn_;
        uint16_t savedNextReg = nextReg_;
        auto savedScopes = scopes_;
        auto savedLabelDefs = labelDefs_;
        int savedLabelCounter = labelCounter_;
        auto savedLoopStack = loopStack_;
        auto savedVarClassType = varClassType_;
        auto savedExcRegions = move(pendingExcRegions_);     // the enclosing method's try/catch regions must survive the lambda
        pendingExcRegions_.clear();

        RFuncBC lamFn;
        string lamName = "$lambda" + (curClassName_.empty() ? string() : curClassName_ + "$") + to_string(lambdaCounter_++) + "(";
        for (size_t i = 0; i < captured.size(); ++i) lamName += "?";
        for (size_t i = 0; i < lam->params.size(); ++i) lamName += "?";
        lamName += ")?";
        lamFn.name = lamName;
        beginFunction(lamFn);
        for (auto& name : captured) declareVar(name, allocReg());
        for (auto& p : lam->params) declareVar(p.name, allocReg());
        lamFn.maxArguments = (uint8_t)(captured.size() + lam->params.size());
        if (lam->exprBody) {
            uint16_t r = compileExpr(lam->exprBody.get());
            emit(retInstr(r));
        } else {
            for (auto& s : lam->blockBody) compileStmt(s.get());
        }
        endFunction();
        lamFn.tableEntry.methodRef = lamFn.name;
        lamFn.tableEntry.name = lamFn.name;
        lamFn.tableEntry.flags = MethodFlags::Public | MethodFlags::Static;
        lamFn.tableEntry.maxRegisters = lamFn.maxRegisters;
        lamFn.tableEntry.maxArguments = lamFn.maxArguments;
        prog_.functions.push_back(move(lamFn));

        curFn_ = savedFn;
        nextReg_ = savedNextReg;
        scopes_ = move(savedScopes);
        labelDefs_ = move(savedLabelDefs);
        labelCounter_ = savedLabelCounter;
        loopStack_ = move(savedLoopStack);
        varClassType_ = move(savedVarClassType);
        pendingExcRegions_ = move(savedExcRegions);

        uint16_t closureReg = allocReg();
        emit({ROp::NewObj, closureReg, 0, 0, 0, 0, prog_.constPool.internClassRef("C$Delegate;")});
        uint16_t fnNameReg = allocReg();
        emit({ROp::LdStr, fnNameReg, 0, 0, 0, 0, prog_.constPool.internString(lamName)});
        emit({ROp::StFld, 0, closureReg, fnNameReg, 0, 0, prog_.constPool.internFieldRef("$fn")});

        uint16_t capturesArrReg = allocReg();
        uint16_t capCountReg = allocReg();
        emit({ROp::LdcInt, capCountReg, 0, 0, (int64_t)captureRegsInEnclosingFn.size()});
        emit({ROp::NewArr, capturesArrReg, capCountReg, 0, 0, 0, prog_.constPool.internTypeRef("?")});
        for (size_t i = 0; i < captureRegsInEnclosingFn.size(); ++i) {
            uint16_t idxReg = allocReg();
            emit({ROp::LdcInt, idxReg, 0, 0, (int64_t)i});
            emit({ROp::StElem, capturesArrReg, idxReg, captureRegsInEnclosingFn[i]});
        }
        emit({ROp::StFld, 0, closureReg, capturesArrReg, 0, 0, prog_.constPool.internFieldRef("$captures")});
        return closureReg;
    }

    uint16_t compileStructLit(const StructLitExpr* x) {
        const string& typeName = x->typeName;

        auto it = structFields_.find(typeName);
        if (it != structFields_.end()) {
            uint16_t r = allocReg();
            emit({ROp::NewObj, r, 0, 0, 0, 0, prog_.constPool.internClassRef(mangleStructName(typeName))});
            auto& fields = it->second;
            for (size_t i = 0; i < x->values.size() && i < fields.size(); ++i) {
                uint16_t valReg = compileValue(x->values[i].get());
                string fname = (i < x->fieldNames.size() && !x->fieldNames[i].empty())
                             ? x->fieldNames[i] : fields[i].first;
                emit({ROp::StFld, 0, r, valReg, 0, 0, prog_.constPool.internFieldRef(fname)});
            }
            return r;
        }

        auto cit = classes_.find(typeName);
        if (cit != classes_.end()) {
            bool isStructLit = cit->second.isStruct;
            if (!x->viaNew && !isStructLit)
                throw runtime_error("RegIRGen: object literal initialization for class '" + typeName
                                     + "' requires 'new' — write 'new " + typeName + "{...}' (line "
                                     + to_string(x->line) + ")");

            auto& fields = cit->second.fieldOrder;
            bool anyNamed = false;
            for (auto& fn : x->fieldNames) if (!fn.empty()) anyNamed = true;
            if (!anyNamed && (isStructLit ? x->values.size() > fields.size() : x->values.size() != fields.size()))
                throw runtime_error("RegIRGen: invalid initialization — class '" + typeName + "' has "
                                     + to_string(fields.size()) + " field(s), but this object literal provides "
                                     + to_string(x->values.size()) + " (line " + to_string(x->line) + ")");
            uint16_t r = allocReg();
            emit({ROp::NewObj, r, 0, 0, 0, 0, prog_.constPool.internClassRef(cit->second.classRef)});
            for (size_t i = 0; i < x->values.size(); ++i) {
                uint16_t valReg = compileValue(x->values[i].get());
                string fname = (i < x->fieldNames.size()) ? x->fieldNames[i] : "";
                if (fname.empty()) {
                    if (i >= fields.size())
                        throw runtime_error("RegIRGen: invalid initialization — class '" + typeName
                                             + "' has no field at position " + to_string(i) + " (line "
                                             + to_string(x->line) + ")");
                    fname = fields[i].first;
                } else {
                    bool found = false;
                    for (auto& f : fields) if (f.first == fname) { found = true; break; }
                    if (!found)
                        throw runtime_error("RegIRGen: invalid initialization — class '" + typeName
                                             + "' has no field named '" + fname + "' (line "
                                             + to_string(x->line) + ")");
                }
                auto pit = cit->second.fieldIsPublicForLiteral.find(fname);
                if (!isStructLit && (pit == cit->second.fieldIsPublicForLiteral.end() || !pit->second))
                    throw runtime_error("RegIRGen: invalid initialization — field '" + fname + "' of class '"
                                         + typeName + "' is not public; object literal initialization can "
                                         + "only set public fields (line " + to_string(x->line) + ")");
                emit({ROp::StFld, 0, r, valReg, 0, 0, prog_.constPool.internFieldRef(fname)});
            }
            return r;
        }

        throw runtime_error("RegIRGen: Type not found " + typeName + " (object literal, line " + to_string(x->line) + ")");
    }
};

