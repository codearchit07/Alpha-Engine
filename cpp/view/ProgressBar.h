#pragma once
#include "View.h"
#include "../core/DirtyFlag.h"

class ProgressBar : public View {
public:
    VIEW_COVARIANT(ProgressBar)
    ProgressBar() { fillWidth=true; h=AU(20); cornerRadius=AU(10); }
    Color fillColor  = Color::hex(0x00E5FF);
    Color fillColor2 = Color::hex(0x00BFA5);
    Color trackColor = Color::hex(0x1A1A2E);
    bool  animated   = true;    // animate fill transitions
    bool  useGradient = true;   // left→right gradient fill

    // Fluent
    ProgressBar& setFillColor(Color c)   { fillColor=c;  MARK_DIRTY; return *this; }
    ProgressBar& setFillColor2(Color c)  { fillColor2=c; MARK_DIRTY; return *this; }
    ProgressBar& setTrackColor(Color c)  { trackColor=c; MARK_DIRTY; return *this; }
    // setRounded(false) = sharp rectangular bar; setRounded(true) = default pill shape
    ProgressBar& setRounded(bool r)      { cornerRadius = r ? AU(10) : 0.f; MARK_DIRTY; return *this; }

    void setProgress(float p, float animDur=0.5f);
    float getProgress() const { return target; }

    void draw() override;

    float displayProgress = 0.f; // public — readable for scene logic
    float target          = 0.f;
};
