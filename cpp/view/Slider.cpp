#include "Slider.h"
#include "../core/Batch.h"
#include "../core/DirtyFlag.h"
#include "../core/Touch.h"

static float trackH() { return AU(9.0f); }   // AU-scaled track thickness

Slider& Slider::setValue(float v) {
    value = v < minVal ? minVal : (v > maxVal ? maxVal : v);
    MARK_DIRTY;
    changedCount++; if(onValueChanged) onValueChanged(value);
    return *this;
}

void Slider::updateFromX(float tx) {
    float ts     = h * 0.42f;
    float trackX = x + ts;
    float trackW = w - ts*2;
    float t = (tx - trackX) / trackW;
    t = t<0?0:(t>1?1:t);
    setValue(minVal + t*(maxVal-minVal));
}

void Slider::draw() {
    if(!visible) return;
    float ts    = h * 0.42f;
    float mid   = y + h*0.5f;
    float trackY= mid - trackH()*0.5f;
    float trackX= x  + ts;
    float trackW= w  - ts*2;
    float n     = normalized();

    // Track
    gBatch.quad(trackX, trackY, trackW, trackH(),
                trackColor.withAlpha(trackColor.a*alpha),
                MODE_ROUND, trackH()*0.5f, 0, baseLayer());

    // Fill gradient
    float fw = trackW * n;
    if(fw > trackH()) {
        Color c1 = fillColor.withAlpha(fillColor.a*alpha);
        Color c2 = fillColor2.withAlpha(fillColor2.a*alpha);
        gBatch.quad(trackX, trackY, fw, trackH(),
                    0,0,1,1, c1,c2,c1,c2,
                    MODE_ROUND, trackH()*0.5f, 0, baseLayer());
    }

    // Thumb
    float thumbX = trackX + n*trackW - ts;
    float thumbY = mid - ts;
    float ts2    = dragging ? ts*1.25f : ts;
    // Shadow
    gBatch.quad(thumbX-(ts2-ts)-1, thumbY-(ts2-ts)+2, ts2*2+2, ts2*2+2,
                Color(0,0,0,0.28f*alpha), MODE_ROUND, ts2+1, 0, baseLayer());
    // Face
    gBatch.quad(thumbX-(ts2-ts), thumbY-(ts2-ts), ts2*2, ts2*2,
                thumbColor.withAlpha(thumbColor.a*alpha),
                MODE_ROUND, ts2, 0, baseLayer());
}

bool Slider::onTouch(float tx, float ty) {
    if(!visible||!contains(tx,ty)) return false;
    dragging = true;
    updateFromX(tx);
    MARK_DIRTY;
    TOUCH._lastConsumer = this;
    return true;
}

void Slider::onTouchMove(float tx, float ty) {
    if(!dragging) return;
    updateFromX(tx);
    MARK_DIRTY;
}

void Slider::onTouchUp(float tx, float ty) {
    dragging = false;
    MARK_DIRTY;
}
