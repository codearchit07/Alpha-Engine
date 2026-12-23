#pragma once
#include "Layout.h"
#include "../core/Dp.h"
#include "core/UIRenderer.h"
#include <cmath>

class ScrollView : public View {
public:
    VIEW_COVARIANT(ScrollView)
    Layout content;
    Color  scrollbarColor = Color(1,1,1,0.28f);
    bool   showScrollbar  = true;

    ScrollView() { wantsMove = true; }  // ← fix: ensures dispatchPointer stores us as gOwner

    void add(View* v)    { content.add(v); }
    void remove(View* v) { content.remove(v); }
    void clear()         { content.clear(); scrollY=0; contentH=0; }

    void layoutContent();
    void update(float dt) override;

    void draw()                override;
    bool onTouch    (float,float) override;
    void onTouchUp  (float,float) override;
    void onTouchMove(float,float) override;

    float scrollY  = 0;
    float contentH = 0;

private:
    float  prevTouchY=0, touchDownY=0;
    float  velocityY=0, scrollDist=0, moveTime=0;
    bool   isDragging=false;
    float  scrollbarAlpha=0;
    View*  activeChild=nullptr;

    float maxScroll() const { float m=contentH-h; return m>0?m:0; }
    void  drawScrollbar();
};
