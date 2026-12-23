#include "engine/Prefs.h"
#include "foundation/Log.h"
#include <map>
#include <mutex>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#undef  TAG
#define TAG "Prefs"

namespace Prefs {
static std::mutex                 sMx;
static std::map<std::string, int> sVals;
static std::string                sPath;
static bool                       sLoaded = false;

static void writeLocked() {
    if (sPath.empty()) return;
    std::string tmp = sPath + ".tmp";
    FILE* f = fopen(tmp.c_str(), "w");
    if (!f) { LOGW("cannot write %s", tmp.c_str()); return; }
    for (auto& kv : sVals) fprintf(f, "%s=%d\n", kv.first.c_str(), kv.second);
    fclose(f);
    rename(tmp.c_str(), sPath.c_str());            // atomic: a kill mid-write never leaves a half file
}

void init(const char* filePath) {
    std::lock_guard<std::mutex> g(sMx);
    if (sLoaded) { LOGI("init: already loaded (%d key(s))", (int)sVals.size()); return; }
    sPath = filePath ? filePath : "";
    FILE* f = sPath.empty() ? nullptr : fopen(sPath.c_str(), "r");
    if (f) {
        char line[160];
        while (fgets(line, sizeof line, f)) {
            char* eq = strchr(line, '=');
            if (!eq) continue;
            *eq = 0;
            sVals[line] = atoi(eq + 1);
        }
        fclose(f);
    }
    sLoaded = true;
    LOGI("init: %s, %d saved key(s)", sPath.c_str(), (int)sVals.size());
}

int getInt(const char* key, int def) {
    std::lock_guard<std::mutex> g(sMx);
    auto it = sVals.find(key ? key : "");
    return it == sVals.end() ? def : it->second;
}

void setInt(const char* key, int value) {
    if (!key || !*key) return;
    std::lock_guard<std::mutex> g(sMx);
    auto it = sVals.find(key);
    if (it != sVals.end() && it->second == value) return;
    sVals[key] = value;
    writeLocked();
}

void flush() {
    std::lock_guard<std::mutex> g(sMx);
    writeLocked();
}
}
