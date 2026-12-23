#include "TextView.h"
#include "../core/FontCache.h"
#include "TextWrap.h"

void TextView::draw() {
    if(!visible || text.empty()) return;
    View::draw();

    Font* f = font ? font : FONTS.body();
    if(!f) return;

    Color c = textColor.withAlpha(textColor.a * alpha);
    if(c.a < 0.01f) return;

    if (!wrap) {
        float tw = f->measureWidth(text.c_str());

        // ── Perfect vertical centering using cap height ───────────────
        // capHeight = height of capital letters above baseline
        // Center the cap-height block within the view height
        float cap = f->capHeight();
        float baselineY = innerY() + (innerH() - cap) * 0.5f + cap;

        float tx;
        switch(align) {
            case Align::CENTER: tx = innerX() + (innerW() - tw) * 0.5f; break;
            case Align::RIGHT:  tx = innerX() +  innerW() - tw;         break;
            default:            tx = innerX();
        }

        f->drawText(text.c_str(), tx, baselineY, c, baseLayer());
        return;
    }

    // ── Wrapped, possibly multi-line ─────────────────────────────────────
    std::vector<std::string> lines = wrapTextToLines(f, text, innerW());
    float cap  = f->capHeight();
    float step = f->lineHeight();
    float blockH = cap + step * (float)(lines.size() - 1);
    float baselineY = innerY() + (innerH() - blockH) * 0.5f + cap;   // block centered in the view

    for (const std::string& line : lines) {
        float tw = f->measureWidth(line.c_str());
        float tx;
        switch(align) {
            case Align::CENTER: tx = innerX() + (innerW() - tw) * 0.5f; break;
            case Align::RIGHT:  tx = innerX() +  innerW() - tw;         break;
            default:            tx = innerX();
        }
        f->drawText(line.c_str(), tx, baselineY, c, baseLayer());
        baselineY += step;
    }
}
