#pragma once
#include "View.h"
#include "../core/DirtyFlag.h"
#include <string>
#include <functional>

class Button : public View {
public:
    VIEW_COVARIANT(Button)
    Button() { w=MATCH_PARENT; h=AU(96); cornerRadius=AU(20); }
    std::string label;
    Color       textColor     = Color::WHITE;
    Color       colorNormal   = Color::hex(0x3D5AFE);
    Color       colorPressed  = Color::hex(0x1A237E);

    // Gradient
    bool  useGradient  = false;
    Color gradientTop  = Color::hex(0x7C4DFF);
    Color gradientBot  = Color::hex(0x3D5AFE);

    // ── Fluent setters ────────────────────────────────────────────
    Button& setLabel(const std::string& s)      { label=s; MARK_DIRTY; return *this; }
    Button& setLabel(const char* s)              { label=s; MARK_DIRTY; return *this; }
    const std::string& getLabel() const          { return label; }
    Button& setTextColor(Color c)                { textColor=c; MARK_DIRTY; return *this; }
    Button& setColorNormal(Color c)              { colorNormal=c; MARK_DIRTY; return *this; }
    Button& setColorPressed(Color c)             { colorPressed=c; MARK_DIRTY; return *this; }
    Button& setGradient(Color top, Color bot)    { gradientTop=top; gradientBot=bot; useGradient=true; MARK_DIRTY; return *this; }

    void draw()               override;
    bool onTouch    (float,float) override;
    void onTouchUp  (float,float) override;
    void onTouchMove(float,float) override;

private:
    bool  pressed     = false;
    bool  _wasDragged = false;
    float rippleX=0, rippleY=0, rippleRadius=0, rippleAlpha=0;
    void  startRipple(float tx, float ty);
    void  drawRipple(float bx, float by, float bw, float bh);
};
