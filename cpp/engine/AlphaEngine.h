#pragma once
// ═════════════════════════════════════════════════════════════════════════════
// engine/AlphaEngine.h — Single master include for the complete AlphaUI Engine.
//
// One import gives you everything:
//   #include "AlphaEngine.h"
//
// Covers:
//   • Full UI system  (View, Layout, Button, TextView, ScrollView, …)
//   • Rendering       (Batch, Renderer3D, Shader/Texture cache)
//   • Engine core     (lifecycle, pause/resume, FPS)
//   • Asset pipeline  (AAssetManager wrapper, texture/font loading)
//   • Animation       (ANIM tweens, Ease curves)
//   • Touch           (TOUCH multi-touch dispatcher)
//   • Timer system    (TIMERS loop/once)
//   • UISystem layers (UI.createButton(), UI.getById<T>(), …)
//   • Screen manager  (SCREENS push/pop with slide transitions)
//   • Toast           (TOAST.show())
//   • Fonts           (FONTS.title(), FONTS.body(), …)
//   • Logging macros  (LOGI / LOGE)
//
// All headers are individually guarded so including engine/AlphaEngine.h multiple
// times or from multiple translation units is safe and zero-cost.
//
// Analogous to Android's:
//   import android.view.*;
//   import android.widget.*;
//   import android.graphics.*;
// ═════════════════════════════════════════════════════════════════════════════

// ── Platform / JNI ────────────────────────────────────────────────────────────
#include <jni.h>
#include <GLES2/gl2.h>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/log.h>
#include <android/input.h>      // AMOTION_EVENT_ACTION_* constants

// ── STL ───────────────────────────────────────────────────────────────────────
#include <chrono>
#include <string>
#include <functional>
#include <vector>
#include <memory>
#include <cmath>
#include <algorithm>
#include <cstdio>

// ── Renderer ──────────────────────────────────────────────────────────────────
#include "core/UIRenderer.h"
#include "core/FontRenderer.h"

// ── Core systems ──────────────────────────────────────────────────────────────
#include "core/Color.h"
#include "core/Dp.h"
#include "core/Anim.h"
#include "core/DirtyFlag.h"
#include "core/FontCache.h"
#include "core/Batch.h"
#include "core/Touch.h"         // TOUCH — multi-touch dispatcher

// ── UI primitives ─────────────────────────────────────────────────────────────
#include "ui/Gradient.h"

// ── Views ─────────────────────────────────────────────────────────────────────
#include "view/View.h"
#include "view/Layout.h"
#include "view/TextView.h"
#include "view/Button.h"
#include "view/ImageView.h"
#include "view/ProgressBar.h"
#include "view/Switch.h"
#include "view/Checkbox.h"
#include "view/Slider.h"
#include "view/ScrollView.h"
#include "view/WebViewBridge.h"
#include "view/Toast.h"
#include "view/ScreenManager.h"

// ── Engine subsystems ─────────────────────────────────────────────────────────
/*
#include "engine/Engine.h"
#include "engine/AssetManager.h"
#include "engine/Timer.h"
#include "render/ShaderCache.h"
#include "render/TextureCache.h"
#include "render/Renderer3D.h"
*/

// ── UISystem (layer-based factory API) ────────────────────────────────────────
#include "ui/UISystem.h"
#include "ui/UILayer.h"
#include "ui/Panel.h"

// ── Convenience macros ────────────────────────────────────────────────────────
#ifndef TAG
#  define TAG "AlphaEngine"
#endif
#ifndef LOGI
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#  define LOGI(...) ((void)0)
#endif
#ifndef LOGE
#  define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)
#endif

// ── Global aliases ────────────────────────────────────────────────────────────
// These macros mirror the engine's naming style and match the
// Android SDK naming convention (single-word singletons).
#define SCREENS  ScreenManager::get()
#define TOAST    Toast::get()
#define FONTS    FontCache::get()
#define ANIM     Anim::get()
#define TIMERS   TimerSystem::get()
#define TOUCH    TouchDispatcher::get()
// (UI is now a class + object defined in ui/UISystem.h — see the Alpha Unit facade there)
#define RENDERER RENDERER3D
