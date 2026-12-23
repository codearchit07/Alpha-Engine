#pragma once
// =============================================================================
// gs_vfs.h - ENGINE ADDITION (not part of upstream G#): a tiny virtual file layer for the VM's module / package lookups.
// =============================================================================
// The VM finds modules (`import threading;` -> <moduleDir>/threading/*.gsrc|.gs) and project packages by opening files. On
// Android the engine's files live inside the APK, where fopen / opendir do not reach. Every file access the VM makes goes
// through here instead. A path that starts with `assets://` (or `res://`) is VIRTUAL and answered by the hooks the host
// installs (the engine installs AAssetManager-backed ones: `assets://modules/lang/List.gsrc` is the APK asset
// `modules/lang/List.gsrc`). Any other path is an ordinary file and works exactly as before, so the desktop tools
// (gsc / gsvm) behave unchanged.
//
//   engine side:   gsvfs::hooks().read   = [](const std::string& p, std::string& out) { ... return true; };
//                  gsvfs::hooks().exists = ...;   gsvfs::hooks().list = ...;
// =============================================================================
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <utility>
#include <vector>

namespace gsvfs {

struct Hooks {
    std::function<bool(const std::string&, std::string&)>                                  read;     // whole file -> out
    std::function<bool(const std::string&)>                                                exists;   // file or directory
    std::function<bool(const std::string&, std::vector<std::pair<std::string, bool>>&)>   list;     // (name, isDir)
};
inline Hooks& hooks() { static Hooks h; return h; }

inline bool isVirtual(const std::string& p) { return p.compare(0, 9, "assets://") == 0 || p.compare(0, 6, "res://") == 0; }

inline bool exists(const std::string& p) {
    if (isVirtual(p)) return hooks().exists && hooks().exists(p);
    struct stat st; return ::stat(p.c_str(), &st) == 0;
}

inline bool readFile(const std::string& p, std::string& out) {
    if (isVirtual(p)) return hooks().read && hooks().read(p, out);
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return true;
}

// entries of a directory (names only, no "." / ".."); false when it is not a directory
inline bool listDir(const std::string& p, std::vector<std::pair<std::string, bool>>& out) {
    out.clear();
    if (isVirtual(p)) return hooks().list && hooks().list(p, out);
    DIR* d = opendir(p.c_str());
    if (!d) return false;
    while (struct dirent* e = readdir(d)) {
        std::string n = e->d_name;
        if (n == "." || n == "..") continue;
        struct stat st;
        bool isDir = ::stat((p + "/" + n).c_str(), &st) == 0 && S_ISDIR(st.st_mode);
        out.push_back({n, isDir});
    }
    closedir(d);
    return true;
}

inline std::string realPath(const std::string& p) {
    if (isVirtual(p)) return p;
    char* r = realpath(p.c_str(), nullptr);
    std::string s = r ? r : p;
    free(r);
    return s;
}

} // namespace gsvfs
