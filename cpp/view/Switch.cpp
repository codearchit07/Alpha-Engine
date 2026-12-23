#include "Switch.h"
#include "../core/Batch.h"
#include "../core/Touch.h"

Switch& Switch::setValue(bool v, bool animate) {
    on = v;
    float target = on ? 1.f : 0.f;
    if(animate)
        ANIM.to(&thumbT, thumbT, target, 0.2f, Ease::outCubic);
    else
        thumbT = target;
    MARK_DIRTY;
    changedCount++; if(onChanged) onChanged(on);
    return *this;
}

void Switch::draw() {
    if(!visible) return;

    // ── Track ─────────────────────────────────────────────────────
    Color track = trackOff.lerp(trackOn, thumbT).withAlpha(alpha);
    gBatch.quad(x, y, w, h, track, MODE_ROUND, h*0.5f, 0, baseLayer());

    // Track glass sheen: top highlight
    float shinH = h * 0.45f;
    Color st(1,1,1, 0.18f * alpha), sb(1,1,1, 0.0f);
    gBatch.quad(x, y, w, shinH, 0,0,1,1, st,st,sb,sb, MODE_ROUND, h*0.5f, 0, baseLayer());

    // ── Thumb ─────────────────────────────────────────────────────
    float pad    = h * 0.10f;
    float diam   = h - pad * 2;
    float travel = w - diam - pad * 2;
    float tx_    = x + pad + thumbT * travel;
    float ty_    = y + pad;

    // Thumb shadow
    gBatch.quad(tx_-1, ty_+2, diam+2, diam+2,
                Color(0,0,0, 0.25f * alpha), MODE_ROUND, (diam+2)*0.5f, 0, baseLayer());

    // Thumb body (slight scale on press)
    float s   = pressed ? 0.88f : 1.0f;
    float off = (diam - diam*s) * 0.5f;
    float td  = diam * s;
    gBatch.quad(tx_+off, ty_+off, td, td,
                thumbColor.withAlpha(alpha), MODE_ROUND, td*0.5f, 0, baseLayer());

    // Thumb glass sheen
    float tsh = td * 0.45f;
    Color tst(1,1,1, 0.35f * alpha), tsb(1,1,1, 0.0f);
    gBatch.quad(tx_+off, ty_+off, td, tsh, 0,0,1,1,
                tst,tst,tsb,tsb, MODE_ROUND, td*0.5f, 0, baseLayer());
}

bool Switch::onTouch(float tx, float ty) {
    if(!visible || !contains(tx, ty)) return false;
    pressed = true;
    downX   = tx;
    downY   = ty;
    MARK_DIRTY;
    TOUCH._lastConsumer = this;
    return true;
}

// Toggle fires on UP only if finger hasn't drifted more than AU(24) from DOWN.
// This prevents accidental toggles when the user starts a scroll gesture on top
// of a Switch.
void Switch::onTouchUp(float tx, float ty) {
    if(!pressed) return;
    pressed = false;
    float dx = tx - downX, dy = ty - downY;
    bool tapped = (dx*dx + dy*dy) < (AU(24) * AU(24));
    if(tapped) setValue(!on);
    MARK_DIRTY;
}
