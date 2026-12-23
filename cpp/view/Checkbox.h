#pragma once
#include "View.h"
#include "../core/DirtyFlag.h"
#include <functional>
#include <string>
#include <cmath>

class Checkbox : public View {
public:
    VIEW_COVARIANT(Checkbox)
    bool        checked      = false;
    Color       boxColor     = Color::hex(0x1E2A35);      // unchecked fill (dark)
    Color       boxBorderColor = Color::hex(0x546E7A);    // unchecked border
    Color       checkedColor = Color::hex(0x3D5AFE);      // checked fill
    Color       checkColor   = Color::WHITE;               // tick color
    Color       labelColor   = Color::WHITE;
    std::string label;

    std::function<void(bool)> onChanged;

    Checkbox() { h=AU(72); fillWidth=true; }

    Checkbox& setValue(bool v, bool animate=true);
    bool getValue() const { return checked; }
    Checkbox& setLabel(const std::string& s){ label=s; MARK_DIRTY; return *this; }
    const std::string& getLabel() const     { return label; }
    Checkbox& setOnChanged(std::function<void(bool)> cb){ onChanged=cb; return *this; }

    void draw()             override;
    bool onTouch(float,float) override;
    void onTouchUp(float,float) override;

private:
    float checkScale = 0.f;
    bool  pressed    = false;
    float downX      = 0.f;
    float downY      = 0.f;
};
