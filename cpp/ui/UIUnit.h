#pragma once
#include <functional>
#include "../core/Dp.h"

// ── UI: the Alpha Unit facade ────────────────────────────────────────────────
// `UI` is BOTH this class (static functions for the Alpha Unit setup) and the
// UISystem object (declared in ui/UISystem.h), so both styles work:
//     UI::setReference(1020, 700);     // design canvas, in Alpha Units (AU)
//     UI::ScaleToScreen(true);         // scale that canvas to the real screen
//     UI.onTouch(x, y);                // the UISystem singleton, as before
// (A variable may hide a class of the same name; a name before "::" only looks
//  up types/namespaces, so UI:: finds the class and UI. finds the object.)
// See core/Dp.h for the details of the unit.
class UI {
public:
    // Design canvas size in AU. Default 1020 x 700.
    static void setReference(float w, float h) { if (DP::refW == w && DP::refH == h) return; DP::refW = w; DP::refH = h; changed(); }
    // true: 1 AU = screen / reference (the UI looks the same on every screen).
    // false: 1 AU falls back to density-based sizing (~half a dp).
    static void ScaleToScreen(bool on)         { if (DP::scaleToScreen == on) return; DP::scaleToScreen = on; changed(); }
    // Fit (default): the whole canvas fits the screen; Width / Height: match one axis.
    static void setScaleMode(DP::ScaleMode m)  { if (DP::scaleMode == m) return; DP::scaleMode = m; changed(); }

    static bool  scaleToScreen()   { return DP::scaleToScreen; }
    static float referenceWidth()  { return DP::refW; }
    static float referenceHeight() { return DP::refH; }
    static float scale()           { return DP::unitPx(); }    // pixels per AU right now
    static float width()           { return DP::widthAU(); }   // screen width  in AU
    static float height()          { return DP::heightAU(); }  // screen height in AU
    static float toPx(float au)    { return DP::px(au); }
    static float toAU(float px)    { return DP::au(px); }

    // Called whenever the unit changes so the UI can rebuild itself at the new size.
    static inline std::function<void()> onScaleChanged;
private:
    static void changed() { if (onScaleChanged) onScaleChanged(); }
};
