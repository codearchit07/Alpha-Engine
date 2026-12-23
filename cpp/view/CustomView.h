#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// CustomView — a fully programmable view you can reshape at runtime.
//
// Key features
// ────────────
//  • setDrawCallback()  — supply your own draw lambda; receives the view's
//                         rect and baseLayer so you can emit any batch quads.
//  • addChild() / removeChild() / findViewById() / findViewByName()
//                       — named child tree, Android-style.
//  • setCustomView()    — embed any existing View* as a "slot" child; the
//                         CustomView sizes and positions it to fill itself
//                         (or to the child's own w/h if it uses WRAP_CONTENT).
//  • Property bag       — setProperty() / getProperty() let you attach
//                         arbitrary float data (health, mana, level …) that
//                         your draw callback or game logic can read back.
//
// Example — HpBar
// ───────────────
//   static CustomView hpBar;
//   hpBar.setId("hpBar")
//        .setPos(x, y).setSize(AU(400), AU(40))
//        .setCornerRadius(AU(20))
//        .setProperty("hp",     100.f)
//        .setProperty("maxHp",  100.f)
//        .setDrawCallback([](float vx, float vy, float vw, float vh, int layer){
//            float hp    = /* fetch from somewhere */;
//            float maxHp = /* fetch from somewhere */;
//            float ratio = (maxHp > 0) ? hp / maxHp : 0.f;
//            // Track
//            gBatch.quad(vx, vy, vw, vh,
//                        Color::hex(0x1A1A2E), MODE_ROUND, AU(20), 0, layer);
//            // Fill — gradient green → red based on ratio
//            Color fill = Color(1.f - ratio, ratio, 0.2f, 1.f);
//            float fw   = vw * ratio;
//            if (fw > 0)
//                gBatch.quad(vx, vy, fw, vh,
//                            fill, MODE_ROUND, AU(20), 0, layer + 1);
//        });
//   screen.add(&hpBar);
//
//   // Anywhere at runtime:
//   auto* bar = (CustomView*)SCREENS.findViewById("hpBar");
//   if (bar) bar->setProperty("hp", playerHp);
//
// Example — setCustomView (embed an existing view as content)
// ────────────────────────────────────────────────────────────
//   static CustomView card;
//   static TextView   title;
//   card.setSize(AU(400), AU(160))
//       .setBackgroundColor(Color::hex(0x1A1A2E))
//       .setCornerRadius(AU(24))
//       .setCustomView(&title);   // title will fill the card
// ─────────────────────────────────────────────────────────────────────────────
#include "View.h"
#include "../core/DirtyFlag.h"
#include "../core/Batch.h"
#include "../core/Touch.h"
#include <functional>
#include <vector>
#include <unordered_map>
#include <string>
#include <algorithm>

class CustomView : public View {
public:
    VIEW_COVARIANT(CustomView)

    // ── Draw callback ──────────────────────────────────────────────────────
    // Signature: (float viewX, float viewY, float viewW, float viewH, int layer)
    // Called inside draw() after the standard background/border pass.
    using DrawCb = std::function<void(float, float, float, float, int)>;

    CustomView& setDrawCallback(DrawCb cb) { _drawCb = cb; MARK_DIRTY; return *this; }
    CustomView& clearDrawCallback()        { _drawCb = nullptr; MARK_DIRTY; return *this; }

    // ── Update callback ────────────────────────────────────────────────────
    // Called every frame from update(dt).
    using UpdateCb = std::function<void(float dt)>;

    CustomView& setUpdateCallback(UpdateCb cb) { _updateCb = cb; return *this; }

    // ── Property bag ───────────────────────────────────────────────────────
    // Attach arbitrary named float values — great for hp, mana, progress, etc.
    CustomView& setProperty(const std::string& key, float value) {
        _props[key] = value;
        MARK_DIRTY;
        return *this;
    }
    float getProperty(const std::string& key, float defaultValue = 0.f) const {
        auto it = _props.find(key);
        return (it != _props.end()) ? it->second : defaultValue;
    }
    bool hasProperty(const std::string& key) const {
        return _props.count(key) > 0;
    }
    CustomView& removeProperty(const std::string& key) {
        _props.erase(key);
        return *this;
    }

    // ── Named child management ─────────────────────────────────────────────
    // Children are drawn in insertion order after the background and drawCb.
    // Their x/y are treated as offsets from this view's top-left corner.
    CustomView& addChild(View* v) {
        if (v) _children.push_back(v);
        MARK_DIRTY;
        return *this;
    }
    CustomView& removeChild(View* v) {
        _children.erase(std::remove(_children.begin(), _children.end(), v),
                        _children.end());
        MARK_DIRTY;
        return *this;
    }
    CustomView& clearChildren() {
        _children.clear();
        _slotView = nullptr;
        MARK_DIRTY;
        return *this;
    }

    // ── setCustomView — Android-style slot child ───────────────────────────
    // Embeds v as the single "content" of this CustomView.
    // v will be positioned and sized to fill this view, unless v uses
    // WRAP_CONTENT for a dimension, in which case its natural size is kept
    // and it is centered on that axis.
    CustomView& setCustomView(View* v) {
        _slotView = v;
        if (v) _children.push_back(v);
        MARK_DIRTY;
        return *this;
    }
    View* getCustomView() const { return _slotView; }

    // ── Find views in the child tree ───────────────────────────────────────
    // Searches this view's children (and their sub-trees if they are also
    // CustomViews) by id or by name.  Returns nullptr if not found.
    View* findViewById(const std::string& searchId) const {
        for (View* v : _children) {
            if (!v) continue;
            if (v->id == searchId) return v;
            // Recurse into nested CustomViews
            if (auto* cv = dynamic_cast<CustomView*>(v)) {
                View* found = cv->findViewById(searchId);
                if (found) return found;
            }
        }
        return nullptr;
    }

    // Find by the human-readable "name" tag (stored separately from id).
    View* findViewByName(const std::string& searchName) const {
        for (View* v : _children) {
            if (!v) continue;
            if (v->id == searchName) return v;  // id doubles as name if not set
            if (auto* cv = dynamic_cast<CustomView*>(v)) {
                View* found = cv->findViewByName(searchName);
                if (found) return found;
            }
        }
        return nullptr;
    }

    // ── Per-frame update ──────────────────────────────────────────────────
    void update(float dt) override {
        View::update(dt);
        if (_updateCb) _updateCb(dt);
        for (View* v : _children)
            if (v) v->update(dt);
    }

    // ── Draw ──────────────────────────────────────────────────────────────
    void draw() override {
        if (!visible || w < 0.f || h < 0.f) return;

        drawShadow();
        drawBorder();
        drawBackground();

        // Run the custom draw callback
        if (_drawCb) _drawCb(x, y, w, h, baseLayer() + 1);

        // ── Lay out and draw the slot child ───────────────────────────────
        if (_slotView) {
            // Width: MATCH_PARENT → fill; WRAP_CONTENT → keep child's own w
            float cw = (_slotView->w == MATCH_PARENT || _slotView->w < 0.f)
                       ? (w - padding.left - padding.right)
                       : _slotView->w;
            float ch = (_slotView->h == MATCH_PARENT || _slotView->h < 0.f)
                       ? (h - padding.top - padding.bottom)
                       : _slotView->h;

            // Center on any WRAP_CONTENT axis
            float cx_ = x + padding.left + (w - padding.left - padding.right - cw) * 0.5f;
            float cy_ = y + padding.top  + (h - padding.top - padding.bottom - ch) * 0.5f;

            float savedX = _slotView->x, savedY = _slotView->y;
            float savedW = _slotView->w, savedH = _slotView->h;
            _slotView->x = cx_;
            _slotView->y = cy_;
            _slotView->w = cw;
            _slotView->h = ch;
            _slotView->uiLayerBase = uiLayerBase;
            _slotView->draw();
            _slotView->x = savedX; _slotView->y = savedY;
            _slotView->w = savedW; _slotView->h = savedH;
        }

        // ── Draw remaining named children (offsets from top-left) ─────────
        for (View* v : _children) {
            if (!v || !v->visible || v == _slotView) continue;
            v->uiLayerBase = uiLayerBase;
            float savedX = v->x, savedY = v->y;
            // Child x/y are relative offsets from this view's top-left
            v->x = x + savedX;
            v->y = y + savedY;
            v->draw();
            v->x = savedX;
            v->y = savedY;
        }
    }

    // ── Touch forwarding ──────────────────────────────────────────────────
    bool onTouch(float tx, float ty) override {
        if (!visible || !contains(tx, ty)) return false;

        // Forward to children in reverse (topmost first)
        for (int i = (int)_children.size() - 1; i >= 0; i--) {
            View* v = _children[i];
            if (!v || !v->visible) continue;
            // Temporarily relocate to absolute position for hit-testing
            float savedX = v->x, savedY = v->y;
            bool isSlot = (v == _slotView);
            if (!isSlot) { v->x = x + savedX; v->y = y + savedY; }
            bool hit = v->contains(tx, ty) && v->onTouch(tx, ty);
            if (!isSlot) { v->x = savedX; v->y = savedY; }
            if (hit) return true;
        }

        // Self touch
        TOUCH._lastConsumer = this;
        if (onTouchDown) onTouchDown(tx, ty);
        if (onClick)     onClick();
        return true;
    }

    void onTouchUp(float tx, float ty) override {
        for (View* v : _children) if (v) v->onTouchUp(tx, ty);
        View::onTouchUp(tx, ty);
    }

    void onTouchMove(float tx, float ty) override {
        for (View* v : _children) if (v && v->wantsMove) v->onTouchMove(tx, ty);
        View::onTouchMove(tx, ty);
    }

private:
    DrawCb   _drawCb;
    UpdateCb _updateCb;

    std::vector<View*>                     _children;
    View*                                  _slotView = nullptr;
    std::unordered_map<std::string, float> _props;
};
