#include <sstream>
#include <algorithm>
#include "Button.h"
#include "TextWrap.h"
#include "../core/Batch.h"
#include "../core/FontCache.h"
#include "../core/DirtyFlag.h"
#include "../core/Touch.h"
#include <cmath>
#include <algorithm>

#include <android/log.h>



#undef TAG
#define TAG "Button"

#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)

// ── Ripple ────────────────────────────────────────────────────────────────────
void Button::startRipple(float tx, float ty) {
    rippleX     = tx - x;
    rippleY     = ty - y;
    rippleAlpha = 0.30f;

    float dx = fmaxf(rippleX, w - rippleX);
    float dy = fmaxf(rippleY, h - rippleY);
    float maxR = sqrtf(dx*dx + dy*dy) * 1.05f;

    rippleRadius = 0;
    ANIM.to(&rippleRadius, 0, maxR,   0.40f, Ease::outCubic);
    ANIM.to(&rippleAlpha,  rippleAlpha, 0, 0.40f, Ease::outQuad);
}

void Button::drawRipple(float bx, float by, float bw, float bh) {
    if(rippleAlpha < 0.01f) return;

    float s  = rippleRadius * 2;
    float rx = bx + rippleX - rippleRadius;
    float ry = by + rippleY - rippleRadius;

    float cx1 = std::max(rx,   bx);
    float cy1 = std::max(ry,   by);
    float cx2 = std::min(rx+s, bx+bw);
    float cy2 = std::min(ry+s, by+bh);
    if(cx2 <= cx1 || cy2 <= cy1) return;

    Color rc(1, 1, 1, rippleAlpha * alpha);
    // Ripple at same layer as button body — submission order puts it on top of bg
    gBatch.quad(cx1, cy1, cx2-cx1, cy2-cy1,
                rc, MODE_ROUND,
                std::min(rippleRadius, std::min((cx2-cx1),(cy2-cy1))*0.5f),
                0, baseLayer());
}

// ── Draw ──────────────────────────────────────────────────────────────────────
void Button::draw() {
    if(!visible) return;
    int bl = baseLayer();   // elevated by 500 when dragging


    // Scale around center
    float bx = x, by = y, bw = w, bh = h;
    if(scaleX != 1.0f || scaleY != 1.0f) {
        bw = w * scaleX; bh = h * scaleY;
        bx = x + (w - bw) * 0.5f;
        by = y + (h - bh) * 0.5f;
    }

    // Shadow — skip when dragging, use same layer as button body
    if(!_dragging && shadow.enabled && shadow.color.a * alpha > 0.01f) {
        Color sc = shadow.color.withAlpha(shadow.color.a * alpha);
        gBatch.shadowQuad(bx, by, bw, bh,
                          shadow.dx, shadow.dy, shadow.blur,
                          sc, cornerRadius, bl);
    }

    // ── Background ────────────────────────────────────────────────
    // Priority: bgTexture (image) → gradient → solid color
    if(bgTexture) {
        // Image background — tinted by alpha, rounded by cornerRadius
        float mode = (cornerRadius > 0) ? MODE_ROUND : MODE_SOLID;
        // Pressed: darken tint slightly
        float tint = pressed ? 0.75f : 1.0f;
        Color ic(tint, tint, tint, alpha);
        gBatch.quad(bx, by, bw, bh, 0,0,1,1, ic,ic,ic,ic,
                    MODE_IMAGE, cornerRadius, bgTexture, bl);
    } else if(useGradient) {
        Color top = pressed ? gradientBot                           : gradientTop;
        Color bot = pressed ? gradientTop.lerp(Color::BLACK, 0.2f) : gradientBot;
        top = top.withAlpha(top.a * alpha);
        bot = bot.withAlpha(bot.a * alpha);
        float mode = (cornerRadius > 0) ? MODE_ROUND : MODE_SOLID;
        gBatch.quad(bx, by, bw, bh, 0,0,1,1,
                    top, top, bot, bot, mode, cornerRadius, 0, bl);
    } else {
        // If setBackgroundColor() was called it sets bgColor — use that as the fill.
        // Otherwise fall back to colorNormal/colorPressed.
        Color base = (bgColor.a > 0.01f)
            ? (pressed ? bgColor.lerp(Color::BLACK, 0.15f) : bgColor)
            : (pressed ? colorPressed : colorNormal);
        Color c = base.withAlpha(base.a * alpha);
        float mode = (cornerRadius > 0) ? MODE_ROUND : MODE_SOLID;
        gBatch.quad(bx, by, bw, bh, c, mode, cornerRadius, 0, bl);
    }

    // Glass sheen — same layer, submitted after bg = on top of bg
    if(glass) {
        float mode = (cornerRadius > 0) ? MODE_ROUND : MODE_SOLID;
        float shinH = bh * 0.42f;
        Color st(1,1,1, 0.14f * alpha), sb(1,1,1, 0.0f);
        gBatch.quad(bx, by, bw, shinH, 0,0,1,1, st,st,sb,sb, mode, cornerRadius, 0, bl);
        float edgeH = bh * 0.08f;
        Color et(0,0,0,0), eb(0,0,0, 0.18f * alpha);
        gBatch.quad(bx, by+bh-edgeH, bw, edgeH, 0,0,1,1, et,et,eb,eb,
                    mode, cornerRadius*0.5f, 0, bl);
    }

    // Ripple — same layer, submitted after bg
    drawRipple(bx, by, bw, bh);

    // Border — a true outline inside the edge (does not tint the button body)
    if(border.width > 0) {
        Color bc = border.color.withAlpha(border.color.a * alpha);
        gBatch.strokeQuad(bx, by, bw, bh, border.width, bc, cornerRadius, bl);
    }

    // Label — same layer as body; submitted LAST so it's on top within this view.
    // Wraps onto multiple lines instead of overflowing past the button's edge
    // when the label doesn't fit at this button's width (narrow weapon-slot
    // buttons with a full weapon name are exactly this case) — see
    // view/TextWrap.h. Single-line buttons (the common case) are completely
    // unaffected: wrapTextToLines() returns the label as one line whenever
    // it already fits, so this is a strict fix, not a behavior change.
    if(!label.empty()) {
        // Pick the largest font whose LONGEST WORD fits the button, so short
        // round buttons ("Shotgun", "Scope") shrink the text instead of being
        // hard-broken mid-word ("Sho tgu n"). Only if even the smallest font
        // can't fit a word do we fall back to wrapTextToLines()'s hard break.
        float pad  = std::min(AU(12.f), bw * 0.04f);
        float maxW = bw - pad * 2.f;
        Font* cands[] = { FONTS.medium(), FONTS.body(), FONTS.small(), FONTS.tiny() };
        Font* f = nullptr;
        bool anyFit = false;
        for (Font* c : cands) {
            if (!c) continue;
            f = c;
            bool fits = true;
            std::istringstream iss(label);
            std::string word;
            while (iss >> word)
                if (c->measureWidth(word.c_str()) > maxW) { fits = false; break; }
            if (fits) { anyFit = true; break; }
        }
        if(f) {
            Color tc  = textColor.withAlpha(textColor.a * alpha);
            // A single long word that fits at no size: draw it on ONE line (a few px of overflow) rather than
            // letting the wrapper hard-break it mid-word ("Shotgu" / "n").
            std::vector<std::string> lines;
            if (!anyFit && label.find(' ') == std::string::npos) lines.push_back(label);
            else                                                 lines = wrapTextToLines(f, label, maxW);
            float cap    = f->capHeight();
            float step   = f->lineHeight();
            float blockH = cap + step * (float)(lines.size() - 1);
            float ty_    = by + (bh - blockH) * 0.5f + cap;
            for (const std::string& line : lines) {
                float tw  = f->measureWidth(line.c_str());
                float tx_ = bx + (bw - tw) * 0.5f;
                f->drawText(line.c_str(), tx_, ty_, tc, bl);
                ty_ += step;
            }
        }
    }
}

// ── Touch ─────────────────────────────────────────────────────────────────────
bool Button::onTouch(float tx, float ty) {
    if(!visible || !contains(tx, ty)) return false;
    if(!pressed) {
        pressed = true;
        startRipple(tx, ty);
        ANIM.to(&scaleX, 1.0f, 0.96f, 0.08f, Ease::outQuad);
        ANIM.to(&scaleY, 1.0f, 0.96f, 0.08f, Ease::outQuad);
    }
    // ── Arm drag if draggable ────────────────────────────────────
    // Button overrides View::onTouch so we must explicitly arm _dragging here.
    _dragging = draggable;
    prevDragX = tx;
    prevDragY = ty;
    if(onTouchDown) onTouchDown(tx, ty);
    // Tell the TouchDispatcher which leaf view owns this pointer so MOVE/UP
    // are routed directly here.  Button overrides View::onTouch entirely so
    // we must set _lastConsumer ourselves (View::onTouch would have done it).
    TOUCH._lastConsumer = this;
    // onClick fires on UP — do NOT call it here.
    return true;
}

void Button::onTouchUp(float tx, float ty) {
    if(!pressed) return;
    pressed    = false;
    _dragging  = false;
    ANIM.to(&scaleX, scaleX, 1.0f, 0.28f, Ease::outElastic);
    ANIM.to(&scaleY, scaleY, 1.0f, 0.28f, Ease::outElastic);
    // Fire onClick only on a clean tap (not after a drag)
    if(!_wasDragged && contains(tx, ty)) { clickCount++; if(onClick) onClick(); }
    _wasDragged = false;
    if(onTouchUp_cb) onTouchUp_cb(tx, ty);
    MARK_DIRTY;
}

// onTouchMove: move the button when draggable, otherwise just update ripple origin
void Button::onTouchMove(float tx, float ty) {
    if(_dragging) {
        float dx = tx - prevDragX;
        float dy = ty - prevDragY;
        x += dx;
        y += dy;
        if(_clampToParent) {
            if(x < 0)               x = 0;
            if(y < 0)               y = 0;
            if(x + w > DP::screenW) x = DP::screenW - w;
            if(y + h > DP::screenH) y = DP::screenH - h;
        }
        // Move the ripple origin with the button so it doesn't detach
        rippleX += dx;
        rippleY += dy;
        _wasDragged = true;
        if(onDrag) onDrag(dx, dy);
        MARK_DIRTY;
    }
    prevDragX = tx;
    prevDragY = ty;
}
