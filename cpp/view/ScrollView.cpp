#include "ScrollView.h"
#include "../core/Batch.h"
#include "../core/DirtyFlag.h"
#include "../core/Touch.h"
#include "core/UIRenderer.h"
#include <GLES2/gl2.h>
#include <cmath>
#include <algorithm>

void ScrollView::layoutContent() {
    float sp   = content.spacing;
    float padL = content.padding.left;
    float padT = content.padding.top;
    float padR = content.padding.right;
    float padB = content.padding.bottom;

    // cy is relative to the top of the scroll content (not screen y).
    // This keeps contentH independent of the ScrollView's y position so
    // maxScroll() = contentH - h is always correct regardless of where the
    // ScrollView lives on screen.
    float cy = padT;
    for(View* v : content.children) {
        if(!v || !v->visible) continue;
        // Resolve MATCH_PARENT width — covers both setWidth(MATCH_PARENT) and
        // the legacy setFillWidth(true) path (which also sets w=MATCH_PARENT).
        if(v->w == MATCH_PARENT || v->w < 0.f)
            v->w = w - padL - padR - v->margin.left - v->margin.right;
        v->x = x + padL + v->margin.left;
        // Store unscrolled y relative to the ScrollView's top edge.
        // draw() will subtract scrollY when actually rendering.
        v->y = y + cy + v->margin.top;
        cy  += v->h + v->margin.top + v->margin.bottom + sp;
    }
    // contentH is the full height of the content, independent of scrollview y.
    contentH = cy + padB;
}

void ScrollView::draw() {
    if(!visible) return;

    // Auto-layout children before drawing — no manual layoutContent() call needed.
    // Position is determined by the ScrollView's own rect, padding and child margins.
    layoutContent();

    // Self-update physics — every ScrollView updates itself regardless of which
    // screen it's on, so fling/spring/scrollbar-fade always work.
    update(gFrameDt);

    drawBackground();
    gBatch.flush();

    // Scissor region in GL window coords (Y is bottom-up in GL).
    GLint sx = (GLint)x;
    GLint sy = (GLint)(gScreenH - (y + h));
    GLint sw = (GLint)w;
    GLint sh = (GLint)h;
    // Clamp scissor to window bounds — negative or oversized values crash some drivers
    if(sx < 0)  { sw += sx; sx = 0; }
    if(sy < 0)  { sh += sy; sy = 0; }
    if(sw <= 0 || sh <= 0) return;

    glEnable(GL_SCISSOR_TEST);
    glScissor(sx, sy, sw, sh);

    for(View* v : content.children) {
        if(!v) continue;
        // Propagate UILayer batch band into each child so their quads land in
        // the correct batch-layer band (same as the ScrollView itself).
        v->uiLayerBase = uiLayerBase;
        float origY = v->y;
        v->y -= scrollY;
        if(v->y + v->h >= y && v->y <= y + h) v->draw();
        v->y = origY;
    }

    gBatch.flush();
    glDisable(GL_SCISSOR_TEST);

    if(showScrollbar) drawScrollbar();
}

void ScrollView::drawScrollbar() {
    float ms = maxScroll();
    if(ms <= 0 || scrollbarAlpha < 0.01f) return;
    float ratio  = h / contentH;
    float trackH = h - AU(16);
    float thumbH = std::max(AU(48), trackH * ratio);
    float travel = trackH - thumbH;
    float thumbY = y + AU(8) + (scrollY / ms) * travel;
    Color c = scrollbarColor.withAlpha(scrollbarColor.a * scrollbarAlpha * alpha);
    // baseLayer()+1 keeps the scrollbar above all content children (same UILayer band)
    // without using a raw offset that could accidentally cross into another band.
    gBatch.quad(x + w - AU(10), thumbY, AU(6), thumbH,
                c, MODE_ROUND, AU(3.f), 0, baseLayer() + 1);
}

void ScrollView::update(float dt) {
    moveTime += dt;

    if(isDragging) { MARK_DIRTY; return; }

    bool changed = false;

    if(std::abs(velocityY) > 1.0f) {
        scrollY   += velocityY * dt;
        velocityY *= powf(0.88f, dt * 60.f);
        changed = true;
    } else {
        velocityY = 0;
    }

    float ms = maxScroll();
    if(scrollY < 0) {
        scrollY += (-scrollY) * std::min(1.f, dt * 16.f);
        if(std::abs(scrollY) < 0.5f) scrollY = 0;
        changed = true;
    } else if(scrollY > ms && ms >= 0) {
        scrollY += (ms - scrollY) * std::min(1.f, dt * 16.f);
        if(std::abs(scrollY - ms) < 0.5f) scrollY = ms;
        changed = true;
    }

    if(scrollbarAlpha > 0.01f) {
        scrollbarAlpha -= dt * 1.8f;
        if(scrollbarAlpha < 0) scrollbarAlpha = 0;
        changed = true;
    }

    if(changed) MARK_DIRTY;
}

bool ScrollView::onTouch(float tx, float ty) {
    if(!visible || !contains(tx, ty)) return false;

    activeChild = nullptr;
    for(int i = (int)content.children.size()-1; i >= 0; i--) {
        View* v = content.children[i];
        if(!v || !v->visible) continue;
        float origY = v->y;
        v->y -= scrollY;
        bool hit = v->contains(tx, ty);
        if(hit) {
            // Forward DOWN for immediate visual feedback (pressed state, ripple…)
            // but do NOT let the child steal pointer ownership — we re-claim it
            // below so MOVE/UP always route here first, enabling scroll even when
            // the finger started on top of a button/switch/etc.
            v->onTouch(tx, ty);
            activeChild = v;
        }
        v->y = origY;
        if(hit) break;
    }

    // Always claim ownership AFTER forwarding to child.
    // This overwrites whatever _lastConsumer the child set, so dispatchPointer
    // stores the ScrollView as gOwner and all MOVE/UP come here.
    TOUCH._lastConsumer = this;

    isDragging     = true;
    prevTouchY     = ty;
    touchDownY     = ty;
    velocityY      = 0;
    scrollDist     = 0;
    moveTime       = 0;
    scrollbarAlpha = 1.f;
    MARK_DIRTY;
    return true;
}

void ScrollView::onTouchMove(float tx, float ty) {
    if(!isDragging) return;

    float delta    = prevTouchY - ty;
    scrollDist    += std::abs(delta);
    float elapsed  = std::max(0.004f, moveTime);
    prevTouchY     = ty;
    moveTime       = 0;

    // Give wantsMove child (Slider) priority before scroll threshold
    if(activeChild && activeChild->wantsMove && scrollDist < AU(16)) {
        float origY = activeChild->y;
        activeChild->y -= scrollY;
        activeChild->onTouchMove(tx, ty);
        activeChild->y = origY;
        MARK_DIRTY;
        return;
    }

    // Scroll threshold crossed — cancel the child's pressed state and start scrolling
    if(activeChild && scrollDist >= AU(20)) {
        float origY = activeChild->y;
        activeChild->y -= scrollY;
        activeChild->onTouchUp(tx, ty);   // cancel: releases pressed state
        activeChild->y = origY;
        activeChild = nullptr;            // no longer tracking a child tap
    }

    if(activeChild) return; // still within tap zone, don't scroll yet

    float ms = maxScroll();
    if(scrollY < 0 || scrollY > ms) delta *= 0.35f;
    velocityY      = delta / elapsed;
    scrollY       += delta;
    scrollbarAlpha = 1.f;
    MARK_DIRTY;
}

void ScrollView::onTouchUp(float tx, float ty) {
    isDragging = false;

    if(activeChild) {
        // Confirmed tap — DOWN was already forwarded, just send UP to complete the action
        float origY = activeChild->y;
        activeChild->y -= scrollY;
        activeChild->onTouchUp(tx, ty);
        activeChild->y = origY;
        activeChild = nullptr;
    } else {
        // Scroll ended — broadcast UP to release any remaining pressed states
        for(View* v : content.children)
            if(v && v->visible) v->onTouchUp(tx, ty);
    }
    MARK_DIRTY;
}
