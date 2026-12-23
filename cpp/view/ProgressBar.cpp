#include "ProgressBar.h"
#include "../core/Batch.h"

void ProgressBar::setProgress(float p, float dur) {
    target = p < 0 ? 0 : (p > 1 ? 1 : p);
    if(animated && dur > 0)
        ANIM.toFrom(&displayProgress, target, dur, Ease::outCubic);
    else
        displayProgress = target;
}

void ProgressBar::draw() {
    if(!visible) return;

    drawShadow();

    // Track background
    Color tc = trackColor.withAlpha(trackColor.a * alpha);
    gBatch.quad(x, y, w, h,
                tc, (cornerRadius > 0 ? MODE_ROUND : MODE_SOLID),
                cornerRadius, 0, baseLayer());

    // Fill
    float fw = w * displayProgress;
    if(fw >= 2.0f) {
        float cr = cornerRadius;
        // Clamp fill radius so it doesn't exceed fill width
        if(cr > fw * 0.5f) cr = fw * 0.5f;

        Color fc  = fillColor.withAlpha(fillColor.a * alpha);
        Color fc2 = fillColor2.withAlpha(fillColor2.a * alpha);

        if(useGradient) {
            // Left→right gradient: TL=BL=fc (left), TR=BR=fc2 (right)
            gBatch.quad(
                x, y, fw, h,
                0, 0, 1, 1,
                fc, fc2, fc, fc2,   // TL, TR, BL, BR
                (cr > 0 ? MODE_ROUND : MODE_SOLID),
                cr, 0, baseLayer()
            );
        } else {
            gBatch.quad(x, y, fw, h,
                        fc, (cr > 0 ? MODE_ROUND : MODE_SOLID),
                        cr, 0, baseLayer());
        }
    }

    // Outline (true stroke) over the track, if a border was set
    if(border.width > 0) {
        Color bc = border.color.withAlpha(border.color.a * alpha);
        gBatch.strokeQuad(x, y, w, h, border.width, bc, cornerRadius, baseLayer());
    }
}
