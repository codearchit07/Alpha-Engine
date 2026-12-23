#pragma once

// ── Alpha Unit (AU) — resolution-independent UI unit ─────────────────────────
// Lay the UI out in a fixed LOGICAL canvas (the "reference resolution",
// default 1020 x 700 AU) and let the engine scale it to whatever the screen is:
//
//     UI::setReference(1020, 700);    // the canvas the UI is designed on
//     UI::ScaleToScreen(true);        // 1 AU = screen_px / reference
//
// Everything in the UI is then written in AU — sizes, positions, corner radii,
// paddings, font sizes:   button.setSize(AU(160), AU(64));
// so the UI looks the same (same proportions of the screen) on every device.
//
//   scale (px per AU)  = min(screenW / refW, screenH / refH)         [Fit, default]
//                        screenW / refW                              [Width]
//                        screenH / refH                              [Height]
//   The canvas is fitted, not stretched, so a screen with a different aspect
//   ratio simply has more (or less) room along one axis: UI::width() and
//   UI::height() give the actual screen size in AU, for anchoring to the edges:
//        float right = UI::width() - 24;          // 24 AU from the right edge
//
// With ScaleToScreen(false) AU falls back to density-based sizing (about half a
// dp), so a UI written in AU still comes out at a sensible size.
//
// DP(x) is kept as an alias of AU(x) for old code. (Old dp values are about
// half the AU value, e.g. DP(80) => AU(160).)

namespace DP {

// Screen density — set once from Java via UI.setDensity()
inline float density = 2.0f; // safe default (xhdpi); overwritten at runtime

// Common screen-relative values (set from resize)
inline float screenW = 0;
inline float screenH = 0;

// ── Alpha Unit configuration ─────────────────────────────────────────────────
enum class ScaleMode { Fit, Width, Height };
inline float     refW          = 1020.f;
inline float     refH          = 700.f;
inline bool      scaleToScreen = false;
inline ScaleMode scaleMode     = ScaleMode::Fit;

// Pixels per Alpha Unit right now.
inline float unitPx() {
    if (scaleToScreen && screenW > 0.f && screenH > 0.f && refW > 0.f && refH > 0.f) {
        float sx = screenW / refW, sy = screenH / refH;
        if (scaleMode == ScaleMode::Width)  return sx;
        if (scaleMode == ScaleMode::Height) return sy;
        return sx < sy ? sx : sy;
    }
    return density * 0.5f;   // fallback: 1 AU ~= half a dp
}

// AU -> pixels
inline float px(float au)  { return au * unitPx(); }
// pixels -> AU
inline float dp(float px_) { return px_ / unitPx(); }
inline float au(float px_) { return px_ / unitPx(); }
// AU -> pixels for font sizes (same scale)
inline float sp(float au_) { return au_ * unitPx(); }

// The screen size expressed in AU
inline float widthAU()  { return screenW / unitPx(); }
inline float heightAU() { return screenH / unitPx(); }

// Percentage of screen width/height (pixels)
inline float vw(float pct) { return screenW * pct * 0.01f; }
inline float vh(float pct) { return screenH * pct * 0.01f; }

} // namespace DP

// Convenience macros
#define AU(x)  DP::px(x)     // Alpha Unit -> pixels
#define DP(x)  DP::px(x)     // legacy alias (see note above)
#define SP(x)  DP::sp(x)
#define VW(x)  DP::vw(x)
#define VH(x)  DP::vh(x)
