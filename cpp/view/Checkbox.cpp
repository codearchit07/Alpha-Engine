#include "Checkbox.h"
#include "../core/Batch.h"
#include "../core/FontCache.h"
#include "../core/Touch.h"
#include <cmath>
#include <algorithm>

Checkbox& Checkbox::setValue(bool v, bool animate) {
    checked = v;
    float target = checked ? 1.f : 0.f;
    if(animate)
        ANIM.to(&checkScale, checkScale, target, 0.22f, Ease::outBack);
    else
        checkScale = target;
    MARK_DIRTY;
    changedCount++; if(onChanged) onChanged(checked);
    return *this;
}

// ── drawTick ──────────────────────────────────────────────────────────────────
// Draws a proper ✓ using staircase quads to simulate two diagonal strokes.
//
// The ✓ shape:
//   Short arm: top-left → valley   (goes right + slightly down)
//   Long arm:  valley   → top-right (goes right + strongly up)
//
// Staircase: each segment is an axis-aligned quad.  With enough steps they
// blend into a smooth diagonal at normal screen density.
//
// `prog` ∈ [0,1]: animation progress. The long arm "draws in" from valley to
// tip; the short arm appears fully from the start (it's short enough).
// ─────────────────────────────────────────────────────────────────────────────
static void drawTick(float bx, float by, float sz, float prog,
                     Color cc, int layer)
{
    if(prog <= 0.01f) return;

    float arm   = sz * 0.125f;     // stroke thickness
    float r     = arm * 0.5f;      // quad corner radius

    // ── Key points (normalised to sz) ─────────────────────────────
    // Valley (bottom of the dip)
    float vx = bx + sz * 0.335f;
    float vy = by + sz * 0.680f;

    // Left tip of short arm
    float lx = bx + sz * 0.095f;
    float ly = by + sz * 0.460f;

    // Right tip of long arm
    float rx = bx + sz * 0.880f;
    float ry = by + sz * 0.145f;

    // ── Short arm  (left tip → valley, 4 steps) ───────────────────
    // Always shown fully once prog > 0 (it's small; instant looks fine).
    {
        const int N = 4;
        float dx = (vx - lx) / N;
        float dy = (vy - ly) / N;
        for(int i = 0; i < N; i++) {
            float qx = lx + i * dx;
            float qy = ly + i * dy;
            gBatch.quad(qx, qy,
                        dx + arm * 0.6f, arm * 2.0f,
                        cc, MODE_ROUND, r, 0, layer);
        }
        // Valley cap
        gBatch.quad(vx - arm, vy - arm, arm * 2.5f, arm * 2.5f,
                    cc, MODE_ROUND, r, 0, layer);
    }

    // ── Long arm  (valley → right tip, 7 steps) ───────────────────
    // Animated: prog controls how many segments are visible.
    {
        const int N = 7;
        float dx = (rx - vx) / N;
        float dy = (ry - vy) / N;   // negative (going upward)
        int visible = (int)std::ceil(N * prog);
        visible = std::min(visible, N);
        for(int i = 0; i < visible; i++) {
            float qx = vx + i * dx;
            float qy = vy + i * dy;
            // Fade the very last partial step for smoothness
            float stepAlpha = (i == visible - 1)
                ? std::fmod(N * prog, 1.0f)
                : 1.0f;
            if(stepAlpha < 0.05f) stepAlpha = 1.0f; // last full step
            Color sc = cc.withAlpha(cc.a * stepAlpha);
            // Height spans upward: position at top of segment
            float segH = std::abs(dy) + arm * 0.6f;
            gBatch.quad(qx,
                        qy + dy - arm * 0.3f,
                        dx + arm * 0.6f, segH,
                        sc, MODE_ROUND, r, 0, layer);
        }
    }
}

void Checkbox::draw() {
    if(!visible) return;

    Font* f = FONTS.body();

    // ── Box geometry ──────────────────────────────────────────────
    float sz   = std::min(h, AU(52.f));
    float bx   = x + AU(4);
    float by_  = y + (h - sz) * 0.5f;
    float rad  = sz * 0.20f;

    // Press: scale the whole box down for tactile feedback
    float pScale = pressed ? 0.86f : 1.0f;
    float pOff   = (sz - sz * pScale) * 0.5f;
    float pbx    = bx  + pOff;
    float pby    = by_ + pOff;
    float psz    = sz  * pScale;
    float prad   = rad * pScale;

    // ── Outer border ring ─────────────────────────────────────────
    float bw      = AU(3.2f);
    Color borderC = checked
        ? checkedColor.lerp(Color(1,1,1,1), 0.30f).withAlpha(alpha)
        : boxBorderColor.withAlpha(0.65f * alpha);
    gBatch.quad(pbx - bw, pby - bw, psz + bw*2, psz + bw*2,
                borderC, MODE_ROUND, prad + bw, 0, baseLayer());

    // ── Box fill ──────────────────────────────────────────────────
    if(checked || checkScale > 0.01f) {
        // Gradient fill (lerp toward full colour as checkScale grows)
        Color ctop = checkedColor.lerp(Color(1,1,1,1), 0.15f)
                                 .withAlpha(alpha * std::min(1.f, checkScale + 0.05f));
        Color cbot = checkedColor.lerp(Color(0,0,0,1), 0.10f)
                                 .withAlpha(alpha * std::min(1.f, checkScale + 0.05f));
        // Blend with box colour for unchecked-to-checked transition
        ctop = boxColor.lerp(ctop, checkScale).withAlpha(alpha);
        cbot = boxColor.lerp(cbot, checkScale).withAlpha(alpha);
        gBatch.quad(pbx, pby, psz, psz, 0,0,1,1,
                    ctop,ctop,cbot,cbot, MODE_ROUND, prad, 0, baseLayer());
    } else {
        Color fc = boxColor.withAlpha((pressed ? 0.80f : 1.0f) * alpha);
        gBatch.quad(pbx, pby, psz, psz, fc, MODE_ROUND, prad, 0, baseLayer());
    }

    // ── Glass sheen on box (always) ───────────────────────────────
    {
        float sh = psz * 0.38f;
        Color st(1,1,1, 0.10f * alpha), sb(1,1,1, 0.0f);
        gBatch.quad(pbx, pby, psz, sh, 0,0,1,1,
                    st,st,sb,sb, MODE_ROUND, prad, 0, baseLayer());
    }

    // ── ✓ Tick ────────────────────────────────────────────────────
    if(checkScale > 0.01f) {
        Color cc = checkColor.withAlpha(alpha * std::min(1.f, checkScale * 1.4f));
        drawTick(pbx, pby, psz, checkScale, cc, baseLayer());
    }

    // ── Label ─────────────────────────────────────────────────────
    if(!label.empty() && f) {
        float cap = f->capHeight();
        float lx  = bx + sz + AU(24);
        float ly  = by_ + (sz - cap) * 0.5f + cap;
        f->drawText(label.c_str(), lx, ly,
                    labelColor.withAlpha(labelColor.a * alpha), baseLayer());
    }
}

bool Checkbox::onTouch(float tx, float ty) {
    if(!visible || !contains(tx, ty)) return false;
    pressed = true;
    downX   = tx;
    downY   = ty;
    MARK_DIRTY;
    TOUCH._lastConsumer = this;
    return true;
}

void Checkbox::onTouchUp(float tx, float ty) {
    if(!pressed) return;
    pressed = false;
    float dx = tx - downX, dy = ty - downY;
    bool tapped = (dx*dx + dy*dy) < (AU(24) * AU(24));
    if(tapped) setValue(!checked);
    MARK_DIRTY;
}
