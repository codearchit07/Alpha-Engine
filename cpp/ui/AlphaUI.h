#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// ui/AlphaUI.h — Master include for the AlphaUI engine.
//
// Replace the 20+ scattered #includes in your screen files with:
//   #include "UI.h"
//
// All headers are individually guarded with #pragma once so including ui/AlphaUI.h
// multiple times or from multiple translation units is safe and zero-cost.
// ─────────────────────────────────────────────────────────────────────────────

// ── Android / JNI ─────────────────────────────────────────────────────────────
#include <jni.h>
#include <GLES2/gl2.h>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/log.h>

// ── STL ───────────────────────────────────────────────────────────────────────
#include <chrono>
#include <string>
#include <functional>
#include <vector>
#include <memory>

// ── Renderer ──────────────────────────────────────────────────────────────────
#include "core/UIRenderer.h"
#include "core/FontRenderer.h"

// ── Core ──────────────────────────────────────────────────────────────────────
#include "core/Color.h"
#include "core/Dp.h"
#include "core/Anim.h"
#include "core/DirtyFlag.h"
#include "core/FontCache.h"
#include "core/Batch.h"
#include "core/Touch.h"         // TOUCH — multi-touch dispatcher

// ── UI helpers ────────────────────────────────────────────────────────────────
#include "ui/Gradient.h"

// ── Views ─────────────────────────────────────────────────────────────────────
#include "view/View.h"
#include "view/Layout.h"
#include "view/TextView.h"
#include "view/Button.h"
#include "view/ImageView.h"
#include "view/ProgressBar.h"
#include "view/CardView.h"
#include "view/Switch.h"
#include "view/Checkbox.h"
#include "view/Slider.h"
#include "view/ScrollView.h"
#include "view/WebViewBridge.h"
#include "view/Toast.h"
#include "view/ScreenManager.h"
#include "view/Joystick.h"
#include "view/EditText.h"    // Android-style single-line text input
#include "view/CustomView.h"  // runtime-modifiable view with named children + property bag

#include "foundation/RuntimeState.h"

#pragma once
void buildScene();

// ── Engine subsystems (optional — remove if not using 3D / asset pipeline) ────
// #include "engine/Engine.h"
// #include "engine/AssetManager.h"
// #include "engine/Timer.h"
// #include "engine/Renderer3D.h"
// #include "ui/UISystem.h"
// #include "ui/UILayer.h"
// #include "ui/Panel.h"

// ── Convenience macros ────────────────────────────────────────────────────────
#ifndef TAG
#  define TAG "UI"
#endif
#define SCREENS ScreenManager::get()
