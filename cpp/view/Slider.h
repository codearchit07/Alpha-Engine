#pragma once
#include "View.h"
#include "../core/DirtyFlag.h"
#include <functional>

class Slider : public View {
public:
    VIEW_COVARIANT(Slider)
    float value   = 0.5f;
    float minVal  = 0.0f;
    float maxVal  = 1.0f;

    Color trackColor  = Color::hex(0x37474F);
    Color fillColor   = Color::hex(0x3D5AFE);
    Color fillColor2  = Color::hex(0x00E5FF);
    Color thumbColor  = Color::WHITE;

    std::function<void(float)> onValueChanged;

    Slider() { w=300; h=AU(88); wantsMove=true; fillWidth=true; }

    Slider& setValue(float v);
    // Set the value WITHOUT firing onValueChanged (used to refresh a UI from the engine state).
    Slider& setValueSilent(float v) { value = v < minVal ? minVal : (v > maxVal ? maxVal : v); MARK_DIRTY; return *this; }
    Slider& setOnValueChanged(std::function<void(float)> cb){ onValueChanged=cb; return *this; }
    float normalized() const {
        return (maxVal>minVal)?(value-minVal)/(maxVal-minVal):0;
    }

    void draw()                override;
    bool onTouch    (float,float) override;
    void onTouchMove(float,float) override;
    void onTouchUp  (float,float) override;

private:
    bool  dragging = false;
    void  updateFromX(float tx);
};
