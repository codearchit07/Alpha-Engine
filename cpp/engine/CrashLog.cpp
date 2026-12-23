#include "CrashLog.h"
#include <android/log.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include <dlfcn.h>
#include <unwind.h>
#include <stdio.h>
#include <stdint.h>
#include <initializer_list>
#include <pthread.h>
#include <stdlib.h>

#define TAGC "CrashLog"
#define CL(...) __android_log_print(ANDROID_LOG_ERROR, TAGC, __VA_ARGS__)

namespace {
// Per-thread "what was running" note. NOT thread_local: the engine is dlopen()ed, and a thread_local here (with
// -ftls-model=initial-exec) made Android's linker refuse to load libmain.so ("TLS symbol (null) ... IE relocation").
// A pthread key has no such restriction and getspecific is safe to call from the signal handler.
pthread_key_t gCrumbKey;
pthread_once_t gCrumbOnce = PTHREAD_ONCE_INIT;
void makeKey() { pthread_key_create(&gCrumbKey, free); }
char* crumb() {
    pthread_once(&gCrumbOnce, makeKey);
    char* b = static_cast<char*>(pthread_getspecific(gCrumbKey));
    if (!b) { b = static_cast<char*>(calloc(1, 96)); if (b) pthread_setspecific(gCrumbKey, b); }
    return b;
}
bool gInstalled = false;
struct sigaction gOld[32];

struct BT { int n; };
_Unwind_Reason_Code onFrame(struct _Unwind_Context* ctx, void* arg) {
    BT* bt = static_cast<BT*>(arg);
    uintptr_t pc = _Unwind_GetIP(ctx);
    if (!pc) return _URC_END_OF_STACK;
    Dl_info info;
    if (dladdr(reinterpret_cast<void*>(pc), &info) && info.dli_fname) {
        const char* base = strrchr(info.dli_fname, '/');
        CL("  #%02d  %s + 0x%lx   %s", bt->n, base ? base + 1 : info.dli_fname,
           (unsigned long)(pc - (uintptr_t)info.dli_fbase), info.dli_sname ? info.dli_sname : "");
    } else {
        CL("  #%02d  pc 0x%lx", bt->n, (unsigned long)pc);
    }
    return ++bt->n >= 40 ? _URC_END_OF_STACK : _URC_NO_REASON;
}

void handler(int sig, siginfo_t* si, void* uc) {
    CL("=== CRASH signal %d (%s) code %d fault addr %p  tid %d ===", sig,
       sig == SIGSEGV ? "SIGSEGV" : sig == SIGBUS ? "SIGBUS" : sig == SIGABRT ? "SIGABRT" : sig == SIGFPE ? "SIGFPE" : "SIGILL",
       si ? si->si_code : 0, si ? si->si_addr : nullptr, (int)gettid());
    {   // read only; never allocate inside the handler
        char* b = static_cast<char*>(pthread_getspecific(gCrumbKey));
        CL("doing: %s", (b && b[0]) ? b : "(none)");
    }
    BT bt{0};
    _Unwind_Backtrace(onFrame, &bt);
    // restore the previous handler (Android's debuggerd) and re-raise so the tombstone is still written
    sigaction(sig, &gOld[sig], nullptr);
    raise(sig);
}
} // namespace

namespace CrashLog {
void Install() {
    if (gInstalled) return;
    gInstalled = true;
    static char altstack[32 * 1024];                    // a stack-overflow crash has no stack left to run the handler on
    stack_t ss{}; ss.ss_sp = altstack; ss.ss_size = sizeof altstack; sigaltstack(&ss, nullptr);
    struct sigaction sa{}; sa.sa_sigaction = handler; sa.sa_flags = SA_SIGINFO | SA_ONSTACK; sigemptyset(&sa.sa_mask);
    for (int s : {SIGSEGV, SIGBUS, SIGABRT, SIGFPE, SIGILL}) sigaction(s, &sa, &gOld[s]);
    CL("crash handler installed");
}
void Set(const char* what) { char* b = crumb(); if (!b) return; strncpy(b, what, 95); b[95] = 0; }
void Set2(const char* a, const char* b2) { char* b = crumb(); if (!b) return; snprintf(b, 96, "%s %s", a, b2); }
}
