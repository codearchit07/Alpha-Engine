#include "Layout.h"
#include <algorithm>

void Layout::add(View* v)    { if(v) children.push_back(v); }
void Layout::remove(View* v) {
    children.erase(std::remove(children.begin(),children.end(),v), children.end());
}
void Layout::clear()         { children.clear(); }

void Layout::layout() {
    if(orientation == Orientation::NONE) {
        // Free-form container (e.g. a Screen / HUD layer): there's no flow
        // to compute, but any child with an anchor set still gets pinned to
        // this container's padded inner rect. Children with anchor == NONE
        // (the default) are left completely alone — manual setPos(), drag,
        // and animation all keep working exactly as before.
        const float innerX = x + padding.left;
        const float innerY = y + padding.top;
        const float innerW = w - padding.left - padding.right;
        const float innerH = h - padding.top  - padding.bottom;
        for(View* v : children) {
            if(v && v->visible && v->anchor != Anchor::NONE) {
                // an anchored child that says match_parent fills the container (minus its anchor margin) - XML: alpha:width="match_parent"
                if(v->w == MATCH_PARENT) v->w = std::max(0.f, innerW - v->anchorMarginX);
                if(v->h == MATCH_PARENT) v->h = std::max(0.f, innerH - v->anchorMarginY);
                v->applyAnchor(innerX, innerY, innerW, innerH);
            }
        }
        return;
    }

    const float padL = padding.left,  padR = padding.right;
    const float padT = padding.top,   padB = padding.bottom;

    // Available space on the main axis (minus padding, before spacing)
    float availW = w - padL - padR;   // for HORIZONTAL: main axis space
    float availH = h - padT - padB;   // for VERTICAL:   main axis space

    bool  isVert = (orientation == Orientation::VERTICAL);

    // ── Pass 1: resolve MATCH_PARENT on CROSS-axis, accumulate fixed sizes ──
    float fixedMain  = 0.f;  // sum of fixed+WRAP_CONTENT children on main axis
    float totalWeight = 0.f;
    int   visCount   = 0;

    for(View* v : children) {
        if(!v || !v->visible) continue;
        visCount++;

        if(isVert) {
            // Cross-axis (width): MATCH_PARENT fills available width minus margins
            if(v->w < 0.f)   // MATCH_PARENT=-1 or WRAP_CONTENT=-2 → fill available
                v->w = availW - v->margin.left - v->margin.right;
            // WRAP_CONTENT on width: keep the view's own w (it knows its content)

            // Main-axis (height):
            if(v->weight > 0.f) {
                totalWeight += v->weight;
                // Don't add to fixedMain — weighted children consume leftover space
            } else if(v->h >= 0.f) {
                // WRAP_CONTENT or fixed: count as fixed
                fixedMain += v->h + v->margin.top + v->margin.bottom;
            }
        } else {
            // HORIZONTAL — axes flip
            // Cross-axis (height): MATCH_PARENT fills available height minus margins
            if(v->h < 0.f)
                v->h = availH - v->margin.top - v->margin.bottom;

            // Main-axis (width):
            if(v->weight > 0.f) {
                totalWeight += v->weight;
            } else if(v->w >= 0.f) {
                fixedMain += v->w + v->margin.left + v->margin.right;
            }
        }
    }

    // Spacing between visible children (N-1 gaps)
    float totalSpacing = (visCount > 1) ? spacing * (visCount - 1) : 0.f;

    // Leftover space on main axis available for weighted children
    float leftover = isVert
        ? (availH - fixedMain - totalSpacing)
        : (availW - fixedMain - totalSpacing);
    if(leftover < 0.f) leftover = 0.f;

    // ── Pass 2: resolve weighted sizes ──────────────────────────────────────
    if(totalWeight > 0.f) {
        for(View* v : children) {
            if(!v || !v->visible || v->weight <= 0.f) continue;
            float share = leftover * (v->weight / totalWeight);
            if(isVert) {
                v->h = share - v->margin.top - v->margin.bottom;
                if(v->h < 0.f) v->h = 0.f;
                // Cross-axis for weighted children too
                if(v->w == MATCH_PARENT)
                    v->w = availW - v->margin.left - v->margin.right;
            } else {
                v->w = share - v->margin.left - v->margin.right;
                if(v->w < 0.f) v->w = 0.f;
                if(v->h == MATCH_PARENT)
                    v->h = availH - v->margin.top - v->margin.bottom;
            }
        }
    }

    // ── Pass 3: position each child ─────────────────────────────────────────
    float cursor = isVert ? padT : padL;

    for(View* v : children) {
        if(!v || !v->visible) continue;

        if(isVert) {
            // ── Main axis (Y) ──────────────────────────────────────
            v->y = y + cursor + v->margin.top;
            cursor += v->h + v->margin.top + v->margin.bottom + spacing;

            // ── Cross axis (X) using layoutGravity ────────────────
            float innerW = availW - v->margin.left - v->margin.right;
            if(v->layoutGravity & Gravity::END) {
                v->x = x + w - padR - v->margin.right - v->w;
            } else if(v->layoutGravity & Gravity::CENTER_HORIZONTAL) {
                v->x = x + padL + v->margin.left + (innerW - v->w) * 0.5f;
            } else {
                // Gravity::START (default)
                v->x = x + padL + v->margin.left;
            }
        } else {
            // ── Main axis (X) ──────────────────────────────────────
            v->x = x + cursor + v->margin.left;
            cursor += v->w + v->margin.left + v->margin.right + spacing;

            // ── Cross axis (Y) using layoutGravity ────────────────
            float innerH = availH - v->margin.top - v->margin.bottom;
            if(v->layoutGravity & Gravity::BOTTOM) {
                v->y = y + h - padB - v->margin.bottom - v->h;
            } else if(v->layoutGravity & Gravity::CENTER_VERTICAL) {
                v->y = y + padT + v->margin.top + (innerH - v->h) * 0.5f;
            } else {
                // Gravity::TOP (default)
                v->y = y + padT + v->margin.top;
            }
        }
    }

    // ── autoSize: shrink-wrap to content ──────────────────────────────────
    if(autoSize) {
        if(isVert)
            h = cursor - spacing + padB;
        else
            w = cursor - spacing + padR;
    }
}

void Layout::draw() {
    if(!visible) return;
    // Always re-layout before drawing so children are correctly positioned
    // even when the Layout was moved, resized, or padding/margin changed at
    // runtime without an explicit layout() call from the caller.
    layout();
    View::draw(); // background
    for(View* v : children) {
        if(v && v->visible) {
            if(v->overlay && !UIOverlay::drawing()) { UIOverlay::queue().push_back(v); continue; }   // drawn last, on top of everything
            // Propagate the UILayer batch band so nested views land in the
            // correct band even when Layout is owned by a UILayer.
            v->uiLayerBase = uiLayerBase;
            v->draw();
        }
    }
}

bool Layout::onTouch(float tx, float ty) {
    if(!visible) return false;
    if(w > 0 && h > 0 && !contains(tx, ty)) return false;
    // Reverse: topmost child (last drawn) gets hit-tested first
    for(int i = (int)children.size()-1; i >= 0; i--) {
        View* v = children[i];
        if(v && v->visible && v->hitTest(tx, ty)) {
            if(v->onTouch(tx, ty)) {
                _activeChild = v;  // remember who owns this touch sequence
                return true;
            }
        }
    }
    _activeChild = nullptr;
    return View::onTouch(tx, ty);
}

// UP: only the child that received DOWN gets the up event.
// Do NOT broadcast to all children — doing so clears _dragging on views that
// are still being held by other simultaneous fingers (multi-touch breakage).
void Layout::onTouchUp(float tx, float ty) {
    if(_activeChild) {
        _activeChild->onTouchUp(tx, ty);
    }
    _activeChild = nullptr;
    View::onTouchUp(tx, ty);  // clear _dragging on the layout itself if set
}

// MOVE: send only to the child that received DOWN.
// This is the critical fix for draggable — without it every view moves.
// Exception: wantsMove children that aren't the active one still need moves
// (e.g. a Slider that sits beside a draggable Button). We send to wantsMove
// children only when there is no active child or the active child is done.
void Layout::onTouchMove(float tx, float ty) {
    if(_activeChild) {
        _activeChild->onTouchMove(tx, ty);
    } else {
        // No active child — broadcast to wantsMove children (Sliders, etc.)
        for(View* v : children)
            if(v && v->visible && v->wantsMove) v->onTouchMove(tx, ty);
    }
}
