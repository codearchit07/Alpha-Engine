#pragma once
#include "Layout.h"
// =============================================================================
// view/CardView.h - a container that looks like a card: a filled panel with a corner radius, an optional outline and an optional elevation
// (drop shadow). It is a Layout (vertical by default), so anything can be put inside it.
//   XML:  <CardView alpha:cornerRadius="8dp" alpha:cardBackgroundColor="#1A1A2E" alpha:strokeColor="#FFFFFF30" alpha:strokeWidth="1dp"
//                   alpha:elevation="4dp" alpha:contentPadding="12dp" alpha:onClick="OnCardTapped"> ... children ... </CardView>
//   (<Card> is the short spelling.) cardBackgroundColor = bgColor, strokeColor / strokeWidth = borderColor / borderWidth, contentPadding = padding.
// Elevation only shows while UI shadows are on (gUIShadows in View.h; they are off for the whole UI by default).
// =============================================================================
class CardView : public Layout {
public:
    VIEW_COVARIANT(CardView)
    CardView() { orientation = Orientation::VERTICAL; w = MATCH_PARENT; h = WRAP_CONTENT; }

    float elevation = 0;
    CardView& setElevation(float e) {
        elevation = e;
        shadow.enabled = e > 0.f;
        if (e > 0.f) { shadow.color = Color(0.f, 0.f, 0.f, 0.35f); shadow.blur = e * 2.f; shadow.dx = 0.f; shadow.dy = e * 0.5f; }
        MARK_DIRTY;
        return *this;
    }
    CardView& setCardBackgroundColor(Color c) { bgColor = c; MARK_DIRTY; return *this; }
    CardView& setStroke(Color c, float width) { setBorder(c, width); return *this; }
    CardView& setContentPadding(float p) { setPadding(p); return *this; }
};
