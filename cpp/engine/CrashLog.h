#pragma once
// =============================================================================
// engine/CrashLog.h — makes a native crash diagnosable from a plain `adb logcat`.
//
// Install() hooks SIGSEGV / SIGBUS / SIGABRT / SIGFPE / SIGILL. On a crash it logs (tag "CrashLog"):
//   • the signal, fault address, thread id
//   • what the engine was doing: the last breadcrumb (Set("...")) — the script method being run,
//     the load step, the frame phase
//   • a backtrace: every frame as  lib.so + 0xOFFSET  (feed the offsets to `addr2line -e lib.so`)
// then re-raises so Android still writes its normal tombstone.
//
// Breadcrumbs are one thread-local char buffer write — cheap enough for per-script-call use.
// =============================================================================
namespace CrashLog {
void Install();                       // call once at startup (idempotent)
void Set(const char* what);           // "what am I doing right now" (copied, truncated to 95 chars)
void Set2(const char* a, const char* b);   // a + " " + b without allocating
}
