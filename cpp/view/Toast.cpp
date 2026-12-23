#define TAG "Toast"
#include "Toast.h"
#include "../core/Batch.h"
#include "../core/FontCache.h"
#include "foundation/Log.h"

void Toast::show(const std::string& msg,
                 float duration, Color bg, Color textCol,
                 Gravity gravity, float offsetY, float opacity_)
{
    Item item;
    item.msg      = msg;
    item.duration = (duration < 0.f) ? defaultDuration : duration;
    item.bg       = (bg.a      < 0.f) ? defaultBg      : bg;
    item.textCol  = (textCol.a < 0.f) ? defaultText     : textCol;
    item.gravity  = gravity;
    item.offsetY  = (offsetY  < 0.f)  ? defaultOffsetY  : offsetY;
    item.opacity  = (opacity_ < 0.f)  ? defaultOpacity  : opacity_;
    pending.push(item);
    MARK_DIRTY;
}

void Toast::startNext() {
    if (pending.empty()) { showing = false; return; }

    const Item& t = pending.front();
    activeMsg     = t.msg;
    activeBg      = t.bg;
    activeText    = t.textCol;
    activeLife    = t.duration;
    activeGravity = t.gravity;
    activeOffsetY = t.offsetY;
    activeOpacity = t.opacity;
    pending.pop();

    showing    = true;
    slidingOut = false;
    slideT     = 0.f;
    opacity    = 0.f;

    ANIM.to(&slideT,  0.f, 1.f, 0.25f, Ease::outCubic);
    ANIM.to(&opacity, 0.f, activeOpacity, 0.18f, Ease::outQuad);
    MARK_DIRTY;
}

void Toast::update(float dt) {
    if (!showing) {
        if (!pending.empty()) startNext();
        return;
    }

    activeLife -= dt;

    if (activeLife < 0.3f && !slidingOut) {
        slidingOut = true;
        ANIM.to(&slideT,  slideT,  0.f, 0.30f, Ease::inCubic);
        ANIM.to(&opacity, opacity, 0.f, 0.25f, Ease::inQuad);
    }

    if (activeLife <= 0.f) {
        slideT = opacity = 0.f;
        slidingOut = false;
        startNext();
    }

    MARK_DIRTY;
}

void Toast::draw() {
    if (!showing || opacity < 0.01f || activeMsg.empty()) return;

    Font* f = FONTS.small();
    if (!f) return;

    const float pH     = AU(30);
    const float pV     = AU(15);
    float textW  = f->measureWidth(activeMsg.c_str());
    float toastW = textW + pH * 2.f;
    float capH   = f->capHeight();
    float toastH = capH + pV * 2.f;
    float radius = toastH * 0.5f;            // full pill
    float toastX = screenW * 0.5f - toastW * 0.5f;

    // Vertical position from gravity
    float shownY, hiddenY;
    switch (activeGravity) {
        case Gravity::Center:
            shownY  = screenH * 0.5f - toastH * 0.5f + activeOffsetY;
            hiddenY = shownY - AU(48);
            break;
        case Gravity::Bottom:
            shownY  = screenH - toastH - activeOffsetY;
            hiddenY = screenH + toastH;
            break;
        default: // Top
            shownY  = activeOffsetY;
            hiddenY = -toastH;
            break;
    }
    float toastY = hiddenY + (shownY - hiddenY) * slideT;

    Color bg  = activeBg.withAlpha(activeBg.a * opacity);
    Color tc  = activeText.withAlpha(activeText.a * opacity);

    // Pill + hairline outline (no drop shadow: the UI has none)
    gBatch.quad(toastX, toastY, toastW, toastH,
                bg, MODE_ROUND, radius, 0, 5001);
    gBatch.strokeQuad(toastX, toastY, toastW, toastH, AU(2.f),
                      Color(1.f, 1.f, 1.f, 0.16f * opacity), radius, 5001);

    // Text
    f->drawText(activeMsg.c_str(), toastX + pH, toastY + pV + capH, tc, 5002);
}
