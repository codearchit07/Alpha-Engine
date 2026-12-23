#pragma once
// =============================================================================
// foundation/Log.h  —  Logging macros for all engine translation units
// =============================================================================
// Usage in any .cpp:
//
//   #define TAG "MySystem"        // define BEFORE including Log.h, or after
//   #include "foundation/Log.h"   // with #undef TAG / #define TAG "MySystem"
//
// If TAG is not defined, falls back to "ENGINE".
// =============================================================================
#include <android/log.h>

#ifndef TAG
#  define TAG "ENGINE"
#endif

// Logging policy: LOGI / LOGD are compiled out (progress chatter). LOGW / LOGE are the logs that are kept: they go to ONE file,
//   <base>/files/logs/engine.log   — opened in write mode ("w") once per run (never appended), flushed per line, and made
//   readable from outside the app (no Shizuku needed) in debug builds (-DALPHA_DEBUG_LOG, the default of buildA7.sh; RELEASE=1 drops it).
// Before Log_init() ran (or when the file could not be opened) they fall back to logcat.
void Log_init(const char* basePath);                                   // call once, first thing; (re)creates files/logs/engine.log
void Log_close();                                                      // flush + close (also done at exit)
void Log_write(int androidPrio, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4)));

#undef  LOGI
#undef  LOGE
#undef  LOGW
#undef  LOGD
#define LOGI(...) ((void)0)
#define LOGD(...) ((void)0)
#define LOGW(...) Log_write(ANDROID_LOG_WARN,  TAG, __VA_ARGS__)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)
