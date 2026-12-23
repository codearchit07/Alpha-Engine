#pragma once
#include "../view/Layout.h"
#include "../ui/Gradient.h"

// ── Panel ─────────────────────────────────────────────────────────────────────
// A styled container (card/panel) that draws a rounded background with optional
// glass sheen, shadow, border, and gradient — then lays out its children.
//
// Panel extends Layout so it supports add(), layout(), and all View setters.
//
// Usage:
//   Panel* card = UI::createPanel();
//   card->setPos(16, 80).setSize(W-32, 200)
//       .setBackgroundColor(Color::hex(0x1A1F2E, 0.92f))
//       .setCornerRadius(AU(28))
//       .setGlass(true)
//       .setShadow(Color(0,0,0,0.35f), AU(36));
//   card->add(&myButton);
//   card->add(&myLabel);
//   card->layout();
// ─────────────────────────────────────────────────────────────────────────────

class Panel : public Layout {
public:
    VIEW_COVARIANT(Panel)

    Panel() {
        orientation = Orientation::VERTICAL;
        autoSize    = false;
    }

    // ── Draw ──────────────────────────────────────────────────────
    void draw() override {
        if(!visible) return;
        View::draw();               // shadow + border + background + glass
        for(View* v : children)
            if(v && v->visible) v->draw();
    }
};
