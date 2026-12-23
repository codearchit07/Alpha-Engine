#pragma once
#include "View.h"
#include <vector>

enum class Orientation { VERTICAL, HORIZONTAL, NONE };

class Layout : public View {
public:
    VIEW_COVARIANT(Layout)
    std::vector<View*> children;
    Orientation orientation = Orientation::NONE;
    // NOTE: padding comes from View::padding (EdgeInsets) — do NOT add a
    //       float padding field here; it would shadow View::setPadding() and
    //       layout() would silently ignore any padding the caller set.
    float spacing = 8;
    bool  autoSize = false;

    // Fluent setter for spacing (padding uses View::setPadding already).
    Layout& setSpacing(float s) { spacing = s; return *this; }
    Layout& setOrientation(Orientation o) { orientation = o; return *this; }
    Layout& setAutoSize(bool a) { autoSize = a; return *this; }

    void add(View* v);
    void remove(View* v);
    void clear();
    void layout();

    void draw()                    override;
    bool onTouch    (float, float) override;
    void onTouchUp  (float, float) override;
    void onTouchMove(float, float) override;

protected:
    // The child that received the last DOWN event.
    // MOVE is sent only to this child — prevents all draggable views moving at once.
    View* _activeChild = nullptr;
};
