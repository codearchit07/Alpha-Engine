#include "View.h"
#include "../core/Batch.h"
#include "../core/Touch.h"
#include <algorithm>
#include <cmath>

// ── Animation helpers ─────────────────────────────────────────────────────────
Tween& View::animAlpha(float to, float dur, EaseFn e){
    return ANIM.toFrom(&alpha, to, dur, e);
}
void View::fadeIn(float dur){
    alpha = 0; animAlpha(1, dur);
}
void View::fadeOut(float dur){
    animAlpha(0, dur);
}

// ── Per-frame update (long-press timer) ───────────────────────────────────────
void View::update(float dt) {
    if(!lpTracking) return;
    lpTimer += dt;
    if(lpTimer >= longPressDuration) {
        lpTracking = false;
        if(onLongPress) onLongPress();
        MARK_DIRTY;
    }
}

// ── Shadow ────────────────────────────────────────────────────────────────────
void View::drawShadow() {
    if(_dragging || !gUIShadows) return;
    if(!shadow.enabled || shadow.color.a * alpha < 0.01f) return;
    Color sc = shadow.color.withAlpha(shadow.color.a * alpha);
    // shadowQuad passes the ORIGINAL view rect + cornerRadius to the GPU so
    // the SDF correctly measures distance from the view edge, producing a
    // true soft glow instead of a solid coloured rectangle.
    gBatch.shadowQuad(x, y, w, h,
                      shadow.dx, shadow.dy, shadow.blur,
                      sc, cornerRadius, baseLayer());
}

// ── Border ────────────────────────────────────────────────────────────────────
void View::drawBorder() {
    if(border.width <= 0) return;
    Color bc = border.color.withAlpha(border.color.a * alpha);
    // A real outline (stroke) drawn INSIDE the edge, after the background. It used
    // to be a bigger filled rounded rect behind the view, which showed only as a
    // thin halo and could not be used on translucent panels.
    gBatch.strokeQuad(x, y, w, h, border.width, bc, cornerRadius, baseLayer());
}

// ── Gradient background ───────────────────────────────────────────────────────
void View::drawGradientBackground() {
    if(!gradient.valid()) return;
    float mode = (cornerRadius > 0) ? MODE_ROUND : MODE_SOLID;

    if(gradient.type == Gradient::Type::RADIAL) {
        Color center = gradient.stops.front().color.withAlpha(gradient.stops.front().color.a * alpha);
        Color edge   = gradient.stops.back().color.withAlpha(gradient.stops.back().color.a * alpha);
        gBatch.radialGradientQuad(x, y, w, h, center, edge, cornerRadius, baseLayer(), 16);
        return;
    }
    if(gradient.type == Gradient::Type::ANGULAR) {
        Color from = gradient.stops.front().color.withAlpha(gradient.stops.front().color.a * alpha);
        Color to   = gradient.stops.back().color.withAlpha(gradient.stops.back().color.a * alpha);
        gBatch.angularGradientQuad(x, y, w, h, from, to, gradient.angle, baseLayer(), 24);
        return;
    }

    // Linear variants: compute corner colors from gradient
    Color tl, tr, bl, br;
    if(gradient.cornerColors(tl, tr, bl, br)) {
        tl = tl.withAlpha(tl.a * alpha); tr = tr.withAlpha(tr.a * alpha);
        bl = bl.withAlpha(bl.a * alpha); br = br.withAlpha(br.a * alpha);
        gBatch.quad(x, y, w, h, 0,0,1,1, tl,tr,bl,br, mode, cornerRadius, 0, baseLayer());
    }
}

// ── Solid / texture background ────────────────────────────────────────────────
void View::drawBackground() {
    // Gradient takes priority over flat color
    if(gradient.valid()) {
        drawGradientBackground();
        if(glass) drawGlass();
        return;
    }
    if(bgTexture) {
        const Color tc = Color::WHITE.withAlpha(alpha);        // the view's alpha fades a texture / vector style too (SetAlpha(0) hides it)
        if(tc.a < 0.01f) return;
        gBatch.quad(x, y, w, h, 0,0,1,1,
                    tc, tc, tc, tc,
                    MODE_IMAGE, 0, bgTexture, baseLayer());
        if(glass) drawGlass();
        return;
    }
    Color c = bgColor.withAlpha(bgColor.a * alpha);
    if(c.a < 0.01f) return;
    float mode = (cornerRadius > 0) ? MODE_ROUND : MODE_SOLID;
    gBatch.quad(x, y, w, h, c, mode, cornerRadius, 0, baseLayer());
    if(glass) drawGlass();
}

// ── Glass sheen ───────────────────────────────────────────────────────────────
void View::drawGlass() {
    float mode = (cornerRadius > 0) ? MODE_ROUND : MODE_SOLID;

    // Top specular highlight (white → transparent)
    float shinH = h * 0.42f;
    Color st(1,1,1, 0.14f * alpha), sb(1,1,1, 0.0f);
    gBatch.quad(x, y, w, shinH, 0,0,1,1, st,st,sb,sb, mode, cornerRadius, 0, baseLayer());

    // Bottom dark edge
    float edgeH = h * 0.08f;
    Color et(0,0,0,0), eb(0,0,0, 0.20f * alpha);
    gBatch.quad(x, y+h-edgeH, w, edgeH, 0,0,1,1, et,et,eb,eb,
                mode, cornerRadius * 0.5f, 0, baseLayer());

    // Left micro-highlight
    float slitW = std::min(AU(5.f), w * 0.04f);
    Color slt(1,1,1, 0.22f * alpha), slb(1,1,1, 0.04f * alpha);
    gBatch.quad(x, y, slitW, h * 0.65f, 0,0,1,1, slt,slt,slb,slb,
                MODE_ROUND, slitW * 0.5f, 0, baseLayer());
}

// ── Custom child rendering ────────────────────────────────────────────────────
// Called by draw() when _customChild != nullptr.
// The child fills the padded inner rect; if it has a fixed dimension that
// dimension is preserved and the child is centred on that axis.
void View::_drawCustomChild() {
    if(!_customChild || !_customChild->visible) return;
    _customChild->uiLayerBase = uiLayerBase;

    float innerW_ = w - padding.left - padding.right;
    float innerH_ = h - padding.top  - padding.bottom;

    float cw = (_customChild->w < 0.f) ? innerW_ : _customChild->w;
    float ch = (_customChild->h < 0.f) ? innerH_ : _customChild->h;

    float cx_ = x + padding.left  + (innerW_ - cw) * 0.5f;
    float cy_ = y + padding.top   + (innerH_ - ch) * 0.5f;

    float sx = _customChild->x, sy = _customChild->y;
    float sw = _customChild->w, sh = _customChild->h;
    _customChild->x = cx_;
    _customChild->y = cy_;
    _customChild->w = cw;
    _customChild->h = ch;
    _customChild->draw();
    _customChild->x = sx; _customChild->y = sy;
    _customChild->w = sw; _customChild->h = sh;
}


void View::draw() {
    if(!visible) return;
    // Skip views whose size hasn't been resolved from MATCH_PARENT / WRAP_CONTENT.
    // Both sentinels are negative. A resolved size is always >= 0.
    if(w < 0.f || h < 0.f) return;

    if(scaleX != 1.0f || scaleY != 1.0f) {
        float ox=x, oy=y, ow=w, oh=h;
        x = cx() - (w * scaleX) * 0.5f;
        y = cy() - (h * scaleY) * 0.5f;
        w *= scaleX;
        h *= scaleY;
        drawShadow();
        drawBackground();
        drawBorder();
        x=ox; y=oy; w=ow; h=oh;
        // Draw custom child after restoring transform
        if(_customChild) _drawCustomChild();
        return;
    }
    drawShadow();
    drawBackground();
    drawBorder();

    // ── Embedded custom child ─────────────────────────────────────────────
    if(_customChild) _drawCustomChild();
}

// ── Touch ─────────────────────────────────────────────────────────────────────
bool View::onTouch(float tx, float ty) {
    if(!visible || !contains(tx, ty)) return false;

    // Long-press tracking
    if(onLongPress) {
        lpTracking = true;
        lpTimer    = 0.f;
        lpDownX    = tx;
        lpDownY    = ty;
    }
    // Drag tracking — always seed prevDrag on DOWN
    prevDragX   = tx;
    prevDragY   = ty;
    _dragging   = draggable;   // arm dragging only if this view is draggable

    if(onTouchDown) onTouchDown(tx, ty);
    if(!draggable) { clickCount++; if(onClick) onClick(); } // base View: fire on DOWN unless draggable
    // Tell the TouchDispatcher which leaf view consumed this DOWN so it can
    // route subsequent MOVE/UP for this pointer directly here — bypassing
    // Layout::_activeChild which is a single shared pointer and would be
    // overwritten by a second simultaneous finger landing on another view.
    TOUCH._lastConsumer = this;
    return true;
}

void View::onTouchUp(float tx, float ty) {
    _dragging  = false;
    lpTracking = false;
    if(onTouchUp_cb) onTouchUp_cb(tx, ty);
}

void View::onTouchMove(float tx, float ty) {
    // Cancel long-press if finger drifts
    if(lpTracking) {
        float dx = tx - lpDownX, dy = ty - lpDownY;
        if(dx*dx + dy*dy > AU(16)*AU(16)) lpTracking = false;
    }

    // ── Drag to move ──────────────────────────────────────────────
    // Only move this specific view if it was the one that received the last DOWN.
    // _dragging is set per-view in onTouch() and cleared in onTouchUp().
    if(_dragging) {
        float dx = tx - prevDragX;
        float dy = ty - prevDragY;
        x += dx;
        y += dy;
        if(_clampToParent) {
            // Keep view fully on screen using global screen dimensions via Dp.h
            if(x < 0)                    x = 0;
            if(y < 0)                    y = 0;
            if(x + w > DP::screenW)      x = DP::screenW - w;
            if(y + h > DP::screenH)      y = DP::screenH - h;
        }
        if(onDrag) onDrag(dx, dy);
        MARK_DIRTY;
    } else if(onDrag) {
        // Non-draggable view with a custom onDrag callback
        onDrag(tx - prevDragX, ty - prevDragY);
        MARK_DIRTY;
    }

    prevDragX = tx;
    prevDragY = ty;
}
