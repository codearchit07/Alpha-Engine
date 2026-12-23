#include "Runtime/ScriptCatalog.h"
#include "Runtime/ScriptBridge.h"
#include "Runtime/ScriptBindings.h"
#include "io/FileSystem.h"
#include <algorithm>
#include <string>
#include <vector>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>

#undef TAG
#define TAG "ScriptCatalog"
#include "foundation/Log.h"

namespace {

bool readViaFileSystem(const char* path, std::string& out) {
    char* buf = nullptr; int size = 0;
    if (!FileSystem::readFile(path, &buf, &size, true)) return false;
    out.assign(buf, (size_t)size);
    FileSystem::freeBuffer(buf);
    return true;
}

void mkdirs(const std::string& dir) {
    for (size_t i = 1; i <= dir.size(); i++)
        if (i == dir.size() || dir[i] == '/') {
            const std::string d = dir.substr(0, i);
            ::mkdir(d.c_str(), 0777);
#ifdef ALPHA_DEBUG_LOG
            ::chmod(d.c_str(), 0777);      // debug builds: readable from outside the app (adb / file manager), like files/logs
#endif
        }
}

bool endsWith(const std::string& s, const char* suf) {
    const size_t n = strlen(suf);
    return s.size() >= n && s.compare(s.size() - n, n, suf) == 0;
}

} // namespace

namespace ScriptCatalog {

bool Compile(const char* deviceDir) {
    LOGI("Load: registering bindings");
    ScriptBindings::RegisterAll();
    ScriptBridge::SetSourceReader(readViaFileSystem);
    if (!ScriptBridge::Init()) return false;

    // 1. the shipped, precompiled program
    if (FileSystem::assetExists("scripts/game.gsrc")) {
        LOGI("Load: precompiled scripts/game.gsrc found");
        if (ScriptBridge::LoadCompiled("res://scripts/game.gsrc")) return true;
        LOGW("Load: scripts/game.gsrc could not be loaded (%s) - trying the .gs sources", ScriptBridge::LastError().c_str());
    }

    // 2. development: every .gs of the scripts folder, compiled together
    std::vector<std::string> names;
    FileSystem::assetList("scripts", names);
    std::vector<std::string> files;
    for (const std::string& n : names) {
        if (!endsWith(n, ".gs")) continue;
        files.push_back("res://scripts/" + n);
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        LOGE("no scripts: assets/scripts has neither game.gsrc nor any .gs file");
        return false;
    }

    std::string outPath;
    if (deviceDir && deviceDir[0]) {
        const std::string dir = std::string(deviceDir) + "/files/scripts";
        mkdirs(dir + "/static");
        outPath = dir + "/static/game.gsrc";                  // the whole-program bundle (ship this one)
        ScriptBridge::SetCompiledOutput(outPath);
        ScriptBridge::SetCompiledScriptsDir(dir);             // + one <Class>.gsrc per script, directly in files/scripts (debug builds)
    }
    LOGI("Load: compiling %d script file(s) from assets/scripts", (int)files.size());
    if (!ScriptBridge::LoadScripts(files)) {
        LOGE("scripts failed to compile - none will run (see the ScriptBridge log above)");
        return false;
    }
    if (!outPath.empty()) {                                     // the fingerprint of the engine API this program was built against
        if (FILE* f = fopen((outPath + ".api").c_str(), "w")) { fprintf(f, "%s\n", ScriptBridge::ApiFingerprint().c_str()); fclose(f); }
#ifdef ALPHA_DEBUG_LOG
        ::chmod(outPath.c_str(), 0666); ::chmod((outPath + ".api").c_str(), 0666);
#endif
        struct stat st; if (::stat(outPath.c_str(), &st) != 0) LOGE("Load: the compiled bundle %s was NOT written", outPath.c_str());
    }
    return true;
}

} // namespace ScriptCatalog
