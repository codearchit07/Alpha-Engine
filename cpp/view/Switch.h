#pragma once
#include "View.h"
#include "../core/DirtyFlag.h"
#include <functional>

class Switch : public View {
public:
    VIEW_COVARIANT(Switch)
    bool  on = false;
    Color trackOn  = Color::hex(0x3D5AFE);
    Color trackOff = Color::hex(0x37474F);
    Color thumbColor = Color::WHITE;

    std::function<void(bool)> onChanged;

    Switch() { w=AU(104); h=AU(60); }

    Switch& setValue(bool v, bool animate=true);
    // Set the state WITHOUT firing onChanged (used to refresh a UI from the engine state).
    Switch& setValueSilent(bool v) { on = v; thumbT = v ? 1.f : 0.f; MARK_DIRTY; return *this; }
    Switch& toggle() { return setValue(!on); }
    bool getValue() const { return on; }
    Switch& setOnChanged(std::function<void(bool)> cb){ onChanged=cb; return *this; }

    void draw()             override;
    bool onTouch(float,float) override;
    void onTouchUp(float,float) override;

private:
    float thumbT   = 0.f;
    bool  pressed  = false;
    float downX    = 0.f;
    float downY    = 0.f;
};
