// foundation/Log.cpp - the single file log (see Log.h)
#include "foundation/Log.h"
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>

namespace {
std::mutex gLogMx;
FILE*      gLogFile = nullptr;
}

void Log_init(const char* basePath) {
    std::lock_guard<std::mutex> lk(gLogMx);
    if (gLogFile) { fclose(gLogFile); gLogFile = nullptr; }
#ifdef ALPHA_DEBUG_LOG
    if (!basePath || !basePath[0]) return;
    const std::string files = std::string(basePath) + "/files";
    const std::string dir   = files + "/logs";
    const std::string path  = dir + "/engine.log";
    mkdir(files.c_str(), 0777); mkdir(dir.c_str(), 0777);
    chmod(files.c_str(), 0777); chmod(dir.c_str(), 0777);          // world-readable/traversable: adb / file managers can open it
    gLogFile = fopen(path.c_str(), "w");                             // "w": one run, one file
    if (!gLogFile) { __android_log_print(ANDROID_LOG_ERROR, "Log", "cannot open %s", path.c_str()); return; }
    chmod(path.c_str(), 0666);
    static bool atexitSet = false;
    if (!atexitSet) { atexitSet = true; atexit(Log_close); }
#else
    (void)basePath;
#endif
}

void Log_close() {
    std::lock_guard<std::mutex> lk(gLogMx);
    if (gLogFile) { fflush(gLogFile); fclose(gLogFile); gLogFile = nullptr; }
}

void Log_write(int prio, const char* tag, const char* fmt, ...) {
    char msg[1024];
    va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof(msg), fmt, ap); va_end(ap);
    std::lock_guard<std::mutex> lk(gLogMx);
    if (!gLogFile) { __android_log_print(prio, tag, "%s", msg); return; }
    fprintf(gLogFile, "%c/%s: %s\n", prio == ANDROID_LOG_ERROR ? 'E' : 'W', tag, msg);
    fflush(gLogFile);                                                // closed-on-crash safe: every line reaches the file
}
