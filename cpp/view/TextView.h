#pragma once
#include "View.h"
#include "core/FontRenderer.h"
#include <string>

enum class Align { LEFT, CENTER, RIGHT };

class TextView : public View {
public:
    VIEW_COVARIANT(TextView)
    TextView() { w=MATCH_PARENT; h=WRAP_CONTENT; }
    std::string text;
    Color       textColor = Color::WHITE;
    Align       align     = Align::LEFT;
    Font*       font      = nullptr;  // null = FONTS.body()
    // When true and text is wider than this view (innerW()), it wraps onto
    // as many lines as needed instead of overflowing past the view's edge —
    // see view/TextWrap.h. Off by default: existing single-line labels
    // (buttons, HUD readouts) that are already sized to fit their text keep
    // their exact current layout; opt in per-view where wrapping is wanted.
    bool        wrap      = false;

    // Fluent API extensions
    TextView& setText(const std::string& t) { text=t; MARK_DIRTY; return *this; }
    TextView& setText(const char* t)         { text=t; MARK_DIRTY; return *this; }
    const std::string& getText() const       { return text; }
    TextView& setTextColor(Color c)          { textColor=c; MARK_DIRTY; return *this; }
    TextView& setAlign(Align a)              { align=a; MARK_DIRTY; return *this; }
    TextView& setFont(Font* f)               { font=f;  MARK_DIRTY; return *this; }
    TextView& setWrap(bool w)                { wrap=w;  MARK_DIRTY; return *this; }

    void draw() override;
};
