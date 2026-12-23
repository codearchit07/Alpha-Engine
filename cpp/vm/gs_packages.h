#pragma once
// Package index: `package Alpha;` is a real name, not a folder hint.
//
// Every .gs file under the project root that starts with `package <name>;` belongs to that package wherever it lives. A file sees
// every public class of its own package without an import, and `import Alpha;` brings in all files of package Alpha - also when
// they sit in different folders. A file with no `package` line keeps the old folder rule (`import helpers;` = folder helpers/).
//
//   api/Vector3.gs    package Alpha;            core/Engine.gs   package Alpha;   <- sees Vector3
//   game/Main.gs      package MyGame; import Alpha;
#include <algorithm>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <fstream>
#include <sstream>
#include <dirent.h>
#include <sys/stat.h>
#include "gs_vfs.h"
#include <cstdlib>

namespace gspkg {

struct Entry { std::string cls, module, path; };           // class (= file base) name, module name "api.Vector3", file path

// the package named by a leading `package X;` ("" when the file has none); skips comments and preprocessor lines
inline std::string declaredPackage(const std::string& src) {
    size_t i = 0, n = src.size();
    for (;;) {
        while (i < n && isspace((unsigned char)src[i])) ++i;
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '/') { while (i < n && src[i] != '\n') ++i; continue; }
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '*') { size_t e = src.find("*/", i + 2); i = e == std::string::npos ? n : e + 2; continue; }
        if (i < n && src[i] == '#') { while (i < n && src[i] != '\n') ++i; continue; }
        break;
    }
    if (src.compare(i, 7, "package") != 0 || i + 7 >= n || !isspace((unsigned char)src[i + 7])) return "";
    i += 7;
    while (i < n && isspace((unsigned char)src[i])) ++i;
    std::string name;
    while (i < n && (isalnum((unsigned char)src[i]) || src[i] == '_' || src[i] == '.')) name += src[i++];
    while (i < n && isspace((unsigned char)src[i])) ++i;
    return (i < n && src[i] == ';') ? name : "";
}

inline std::string realPath(const std::string& p) { return gsvfs::realPath(p); }

class Index {
public:
    std::map<std::string, std::vector<Entry>> byPackage;
    explicit Index(const std::string& root, const std::string& skipDir) {
        std::string skip = skipDir.empty() ? std::string() : realPath(skipDir);
        size_t budget = 4000;
        walk(root, "", skip, 0, budget, root);
    }
private:
    void walk(const std::string& dir, const std::string& rel, const std::string& skip, int depth, size_t& budget, const std::string& root) {
        if (depth > 10 || budget == 0) return;
        std::vector<std::pair<std::string, bool>> ents;
        if (!gsvfs::listDir(dir, ents)) return;
        std::sort(ents.begin(), ents.end());
        for (auto& en : ents) {
            const std::string& f = en.first;
            if (f.empty() || f[0] == '.') continue;
            std::string full = dir + "/" + f;
            if (en.second) {
                if (f == "node_modules" || f == "build" || f == "bin" || f == "obj") continue;
                if (!skip.empty() && realPath(full) == skip) continue;       // the system module directory has its own rules
                walk(full, rel.empty() ? f : rel + "." + f, skip, depth + 1, budget, root);
            } else if (f.size() > 3 && f.compare(f.size() - 3, 3, ".gs") == 0 && budget > 0) {
                --budget;
                std::string text; if (!gsvfs::readFile(full, text)) continue;
                std::string pkg = declaredPackage(text);
                if (pkg.empty()) continue;
                std::string base = f.substr(0, f.size() - 3);
                byPackage[pkg].push_back({base, rel.empty() ? base : rel + "." + base, full});
            }
        }
    }
};

// all files of package `pkg` under `root` (cached per root)
// ENGINE PATCH: the cache lives in a function so the host can drop it (resetCache()) before it recompiles scripts whose files
// changed (the engine reloads scripts without restarting the process).
inline std::map<std::string, Index*>& indexCache() { static std::map<std::string, Index*> cache; return cache; }
inline void resetCache() { for (auto& kv : indexCache()) delete kv.second; indexCache().clear(); }

inline const std::vector<Entry>& filesOf(const std::string& root, const std::string& skipDir, const std::string& pkg) {
    auto& cache = indexCache();
    static const std::vector<Entry> none;
    std::string key = root + "|" + skipDir;
    auto it = cache.find(key);
    if (it == cache.end()) it = cache.emplace(key, new Index(root.empty() ? "." : root, skipDir)).first;
    auto p = it->second->byPackage.find(pkg);
    return p == it->second->byPackage.end() ? none : p->second;
}

} // namespace gspkg
