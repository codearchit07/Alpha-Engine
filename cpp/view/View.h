#pragma once
#include <functional>
#include <vector>
#include <string>
#include <GLES2/gl2.h>
#include "../core/Color.h"
#include "../core/Anim.h"
#include "../core/Dp.h"
#include "../core/DirtyFlag.h"
#include "../ui/Gradient.h"
#include "../foundation/NodeObject.h"

// ── Android-style layout size constants ──────────────────────────────────────
// Pass to setWidth() / setHeight() exactly like Android's MATCH_PARENT / WRAP_CONTENT.
//   MATCH_PARENT  — fill the parent's available space on that axis
//   WRAP_CONTENT  — size to the view's own content; the parent won't override it
static constexpr float MATCH_PARENT = -1.f;
static constexpr float WRAP_CONTENT = -2.f;

// ── Gravity flags (layout_gravity) ────────────────────────────────────────────
// Combine with | to express e.g. CENTER or END|BOTTOM.
// Used as child.layoutGravity inside a Layout parent.
namespace Gravity {
    static constexpr int START             = 0x01;  // left edge (default)
    static constexpr int END               = 0x02;  // right edge
    static constexpr int CENTER_HORIZONTAL = 0x04;  // centered on X
    static constexpr int TOP               = 0x10;  // top edge (default)
    static constexpr int BOTTOM            = 0x20;  // bottom edge
    static constexpr int CENTER_VERTICAL   = 0x40;  // centered on Y
    static constexpr int CENTER            = CENTER_HORIZONTAL | CENTER_VERTICAL;
    static constexpr int CENTER_IN_PARENT  = CENTER;  // alias
}

// ── Anchor points (screen/parent-relative positioning) ───────────────────────
// Pins a view's corner/edge/center to the matching point on its parent's
// padded inner rect, offset by an optional margin — replaces hand-computed
// formulas like `.setPos(W - pad - w, H - pad - h)` for HUD elements that
// need to track the screen edges.
//   gJoystick.setAnchor(Anchor::BOTTOM_LEFT,  AU(40), AU(40));
//   btn_jump .setAnchor(Anchor::BOTTOM_RIGHT, AU(40), AU(170));
// Resolved automatically every frame by Layout::layout() for any parent
// with orientation == Orientation::NONE (free-form screens/HUD layers).
// Anchoring only ever sets x/y — set w/h first so the math uses the view's
// final size. A view with anchor == NONE (default) is completely unaffected
// and keeps whatever x/y was set manually, animated, or dragged.
namespace Anchor {
    static constexpr int NONE          = 0;
    static constexpr int TOP_LEFT      = 1;
    static constexpr int TOP_CENTER    = 2;
    static constexpr int TOP_RIGHT     = 3;
    static constexpr int CENTER_LEFT   = 4;
    static constexpr int CENTER        = 5;
    static constexpr int CENTER_RIGHT  = 6;
    static constexpr int BOTTOM_LEFT   = 7;
    static constexpr int BOTTOM_CENTER = 8;
    static constexpr int BOTTOM_RIGHT  = 9;
}

// UI drop shadows are OFF for the whole UI (set true to bring them back). Fewer quads per frame as a bonus.
inline bool gUIShadows = false;

struct Shadow {
    float dx=0, dy=4, blur=14;
    Color color = Color(0,0,0,0.35f);
    bool  enabled = false;
    Shadow& setOffset(float x,float y){ dx=x;dy=y;return*this; }
    Shadow& setBlur(float b)          { blur=b;return*this; }
    Shadow& setColor(Color c)         { color=c;return*this; }
    Shadow& setEnabled(bool e)        { enabled=e;return*this; }
};

struct Border {
    float width=0;
    Color color=Color::WHITE;
    Border& setWidth(float w){ width=w;return*this; }
    Border& setColor(Color c){ color=c;return*this; }
};

struct EdgeInsets {
    float top=0,right=0,bottom=0,left=0;
    EdgeInsets()=default;
    EdgeInsets(float a):top(a),right(a),bottom(a),left(a){}
    EdgeInsets(float v,float h):top(v),right(h),bottom(v),left(h){}
    EdgeInsets(float t,float r,float b,float l):top(t),right(r),bottom(b),left(l){}
};

class View : public NodeObject {
public:
    static inline const NodeType Type{"View", &NodeObject::Type};
    View() : NodeObject(&Type) {}
    ~View() override = default;

    // ── NodeObject: identity + activity (a hidden view is an inactive one) ─────────────
    const char* GetName()  const override { return id.c_str(); }
    void        SetName(const char* n) override { id = n ? n : ""; }
    bool        IsActive() const override { return visible; }
    void        SetActive(bool a) override { setVisible(a); }

    // ── Identity ──────────────────────────────────────────────────
    std::string id;
    std::string styleName;          // the style file applied (alpha:style="x.xml" / Button.SetStyle): re-applying the same one is a no-op

    // ── Layout ────────────────────────────────────────────────────
    // x, y are computed by the parent Layout — do not set them manually
    // unless the view is NOT inside a Layout (e.g. root screen background).
    // w, h accept MATCH_PARENT or WRAP_CONTENT in addition to pixel values.
    float x=0, y=0, w=MATCH_PARENT, h=WRAP_CONTENT;
    int   layer=0;

    // ── Android-style layout params ───────────────────────────────
    // weight  : proportional share of remaining space (like layout_weight).
    //           Set w=0 + weight>0 for equal-width items in a horizontal row.
    // layoutGravity : how this view aligns within its parent on the CROSS-axis
    //           (e.g. END-align a button in a vertical layout → right edge).
    float weight        = 0.f;
    int   layoutGravity = Gravity::START | Gravity::TOP;

    // ── Anchor (parent-relative positioning) ────────────────────────
    // See namespace Anchor above. NONE (default) = unaffected.
    int   anchor        = Anchor::NONE;
    float anchorMarginX = 0.f;
    float anchorMarginY = 0.f;

    // ── Visual ────────────────────────────────────────────────────
    Color      bgColor     = Color::TRANSPARENT;
    GLuint     bgTexture   = 0;
    float      cornerRadius = 0;
    Shadow     shadow;
    Border     border;
    EdgeInsets padding;
    EdgeInsets margin;
    Gradient   gradient;

    // ── Transform ─────────────────────────────────────────────────
    float alpha    = 1.f;
    float scaleX   = 1.f;
    float scaleY   = 1.f;
    float rotation = 0.f;   // degrees

    // ── Flags ─────────────────────────────────────────────────────
    bool visible   = true;
    // Overlay: the view is drawn AFTER everything else on the screen (above every screen and every non-overlay view, whatever its place in
    // the tree), and it gets the touches first. alpha:overlay="true". Its position is still laid out by its parent.
    bool overlay   = false;
    bool wantsMove = false;
    bool fillWidth = false;
    bool glass     = false;
    // When draggable=true the view moves with the finger automatically.
    // setDraggable(true) also sets wantsMove=true so ScrollView won't
    // swallow the move events.
    bool draggable = false;
    // Touch pass-through. false (default): a touch that lands on this view is
    // fully consumed by the UI — it never also rotates the camera. true: the
    // touch is delivered to this view AND the same finger's drag still passes
    // through to the camera (aim-while-firing). Only the fire button sets it.
    bool ghostTouch = true;         // GhostTouch: a finger that lands on this view may still drag the camera (default). false = the view swallows the touch (a loading screen, a panel)

    // ── Touch callbacks ───────────────────────────────────────────
    // Script-facing event counters: bumped at the dispatch point, so they keep counting even when a
    // screen rebuild replaces the onClick/onChanged callbacks. Polled via ConsumeClick()/ConsumeChanged().
    // Generic 'is on' flag for toggle-style views (sprint, scope ...). The screen code that owns the toggle
    // keeps it current each frame; scripts read it as  btn.On  — no game-specific native query needed.
    bool                             stateOn      = false;
    int                              clickCount   = 0;
    int                              changedCount = 0;
    std::function<void()>            onClick;
    std::function<void(float,float)> onTouchDown;
    std::function<void(float,float)> onTouchUp_cb;
    std::function<void(float,float)> onDrag;
    std::function<void()>            onLongPress;
    std::function<void(bool)>        onHover;

    float longPressDuration = 0.5f;

    // ── ID ────────────────────────────────────────────────────────
    View& setId(const std::string& s)  { id=s; return *this; }
    const std::string& getId() const   { return id; }

    // ── Position ──────────────────────────────────────────────────
    // setPos / setX / setY still exist for views NOT inside a Layout
    // (e.g. a draggable overlay, or the root Screen itself).
    // Inside a Layout, position is computed automatically — do not call these.
    View& setX(float v)                { x=v; MARK_DIRTY; return *this; }
    View& setY(float v)                { y=v; MARK_DIRTY; return *this; }
    View& setPos(float px,float py)    { x=px; y=py; MARK_DIRTY; return *this; }
    View& setPosition(float px,float py){ return setPos(px,py); }
    float getX() const                 { return x; }
    float getY() const                 { return y; }

    // ── Anchor ────────────────────────────────────────────────────
    // Pins this view to a point on its parent's inner rect instead of a
    // manually-computed x/y. Example, replacing:
    //   gJoystick.setPos(joyPad, H - joyPad - joyD).setSize(joyD, joyD);
    // with:
    //   gJoystick.setSize(joyD, joyD).setAnchor(Anchor::BOTTOM_LEFT, joyPad, joyPad);
    // The parent Layout re-resolves this on every layout() pass, so it also
    // survives a reference-resolution / screen-size change without needing
    // the position formula to be re-run by hand.
    View& setAnchor(int a, float marginX = 0.f, float marginY = 0.f) {
        anchor = a; anchorMarginX = marginX; anchorMarginY = marginY;
        MARK_DIRTY; return *this;
    }
    View& clearAnchor() { anchor = Anchor::NONE; MARK_DIRTY; return *this; }
    int   getAnchor() const { return anchor; }

    // Resolves x,y from `anchor` against a parent's padded inner rect
    // (px,py = inner top-left, pw,ph = inner width/height). No-op if
    // anchor == Anchor::NONE. Uses this view's current w/h, so make sure
    // those are already resolved (not left as MATCH_PARENT/WRAP_CONTENT)
    // before calling this directly outside of Layout::layout().
    void applyAnchor(float px, float py, float pw, float ph) {
        switch (anchor) {
            case Anchor::TOP_LEFT:
                x = px + anchorMarginX;          y = py + anchorMarginY;          break;
            case Anchor::TOP_CENTER:
                x = px + (pw - w) * 0.5f;        y = py + anchorMarginY;          break;
            case Anchor::TOP_RIGHT:
                x = px + pw - w - anchorMarginX; y = py + anchorMarginY;          break;
            case Anchor::CENTER_LEFT:
                x = px + anchorMarginX;          y = py + (ph - h) * 0.5f;        break;
            case Anchor::CENTER:
                x = px + (pw - w) * 0.5f;        y = py + (ph - h) * 0.5f;        break;
            case Anchor::CENTER_RIGHT:
                x = px + pw - w - anchorMarginX; y = py + (ph - h) * 0.5f;        break;
            case Anchor::BOTTOM_LEFT:
                x = px + anchorMarginX;          y = py + ph - h - anchorMarginY; break;
            case Anchor::BOTTOM_CENTER:
                x = px + (pw - w) * 0.5f;        y = py + ph - h - anchorMarginY; break;
            case Anchor::BOTTOM_RIGHT:
                x = px + pw - w - anchorMarginX; y = py + ph - h - anchorMarginY; break;
            case Anchor::NONE:
            default:
                break;
        }
    }

    // ── Size ──────────────────────────────────────────────────────
    // Accepts pixel values, MATCH_PARENT (-1), or WRAP_CONTENT (-2).
    //   setWidth(MATCH_PARENT)  → fill available width from parent
    //   setHeight(WRAP_CONTENT) → size to intrinsic content height
    //   setWidth(AU(320))       → fixed pixel size
    View& setWidth(float v)            { w=v; MARK_DIRTY; return *this; }
    View& setHeight(float v)           { h=v; MARK_DIRTY; return *this; }
    View& setSize(float sw,float sh)   { w=sw; h=sh; MARK_DIRTY; return *this; }
    float getWidth()  const            { return w; }
    float getHeight() const            { return h; }

    // ── Android-style layout params ───────────────────────────────
    // weight: proportional main-axis size within the parent Layout.
    //   Usage: setWidth(0).setWeight(1) — equal share of horizontal space.
    View& setWeight(float wt)          { weight=wt; return *this; }
    // layoutGravity: cross-axis alignment within the parent Layout.
    //   e.g. setLayoutGravity(Gravity::CENTER_HORIZONTAL) centres this
    //   view horizontally inside a VERTICAL parent.
    View& setLayoutGravity(int g)      { layoutGravity=g; return *this; }

    // ── Appearance ────────────────────────────────────────────────
    View& setBackgroundColor(Color c)    { bgColor=c; MARK_DIRTY; return *this; }
    View& setBackgroundImage(GLuint tex) { bgTexture=tex; MARK_DIRTY; return *this; }
    View& setCornerRadius(float r)       { cornerRadius=r; MARK_DIRTY; return *this; }
    View& setAlpha(float a)              { alpha=a; MARK_DIRTY; return *this; }
    View& setVisible(bool v)             { visible=v; MARK_DIRTY; return *this; }
    View& setLayer(int l)                { layer=l; return *this; }
    View& GhostTouch(bool v = true)      { ghostTouch=v; return *this; }
    View& setFillWidth(bool f)           { fillWidth=f; if(f) w=MATCH_PARENT; return *this; }
    View& setGlass(bool g)               { glass=g; MARK_DIRTY; return *this; }
    // Draggable: the view tracks the finger and repositions itself.
    // clamp=true keeps the view within [0..screenW]×[0..screenH].
    View& setDraggable(bool d, bool clamp=false) {
        draggable      = d;
        wantsMove      = d;   // prevents ScrollView from consuming MOVE events
        _clampToParent = clamp;
        return *this;
    }
    bool isDraggable() const { return draggable; }
    float getAlpha()  const              { return alpha; }
    bool  isVisible() const              { return visible; }

    // ── Gradient ──────────────────────────────────────────────────
    View& setGradient(const Gradient& g) { gradient=g; MARK_DIRTY; return *this; }
    View& clearGradient()                { gradient.type=Gradient::Type::NONE; MARK_DIRTY; return *this; }

    // ── Transform ─────────────────────────────────────────────────
    View& setScale(float s)  { scaleX=scaleY=s; MARK_DIRTY; return *this; }
    View& setScaleX(float s) { scaleX=s; MARK_DIRTY; return *this; }
    View& setScaleY(float s) { scaleY=s; MARK_DIRTY; return *this; }
    View& setRotation(float d){ rotation=d; MARK_DIRTY; return *this; }
    float getRotation() const { return rotation; }

    // ── Shadow ────────────────────────────────────────────────────
    View& setShadow(Color c, float blur=14, float dx=0, float dy=4){
        shadow.color=c; shadow.blur=blur; shadow.dx=dx; shadow.dy=dy;
        shadow.enabled=true; MARK_DIRTY; return *this;
    }
    View& setShadowEnabled(bool e){ shadow.enabled=e; MARK_DIRTY; return *this; }

    // ── Border ────────────────────────────────────────────────────
    View& setBorder(Color c, float bw=1){
        border.color=c; border.width=bw; MARK_DIRTY; return *this;
    }

    // ── Padding / Margin ──────────────────────────────────────────
    View& setPadding(float a)                        { padding=EdgeInsets(a); return *this; }
    View& setPadding(float v,float h_)               { padding=EdgeInsets(v,h_); return *this; }
    View& setPadding(float t,float r,float b,float l){ padding=EdgeInsets(t,r,b,l); return *this; }
    EdgeInsets getPadding() const                    { return padding; }

    View& setMargin(float a)                         { margin=EdgeInsets(a); return *this; }
    View& setMargin(float v,float h_)                { margin=EdgeInsets(v,h_); return *this; }
    View& setMargin(float t,float r,float b,float l) { margin=EdgeInsets(t,r,b,l); return *this; }
    EdgeInsets getMargin() const                     { return margin; }

    // ── Embedded child view (Android-style setCustomView) ─────────────────
    // Attaches a single child that is drawn inside this view's padded bounds.
    // The child is sized to fill (MATCH_PARENT) by default; if it has a fixed
    // w/h those are preserved and it is centered on the remaining space.
    // For full-featured child trees, named views, and property bags use the
    // dedicated CustomView class (view/CustomView.h).
    //
    // Usage:
    //   card.setSize(AU(400), AU(120))
    //       .setBackgroundColor(Color::hex(0x1A1A2E))
    //       .setCustomView(&myTextView);
    View& setCustomView(View* child) { _customChild = child; MARK_DIRTY; return *this; }
    View* getCustomView() const      { return _customChild; }

    // ── Touch callbacks ───────────────────────────────────────────
    View& setOnClick(std::function<void()> cb)              { onClick=cb; return *this; }
    View& setOnTouchDown(std::function<void(float,float)> cb){ onTouchDown=cb; return *this; }
    View& setOnTouchUp(std::function<void(float,float)> cb) { onTouchUp_cb=cb; return *this; }
    View& setOnDrag(std::function<void(float,float)> cb)    { onDrag=cb; return *this; }
    View& setOnLongPress(std::function<void()> cb)          { onLongPress=cb; return *this; }
    View& setOnHover(std::function<void(bool)> cb)          { onHover=cb; return *this; }

    // ── Animation ─────────────────────────────────────────────────
    Tween& animAlpha   (float to, float dur, EaseFn e=Ease::outQuad);
    void   fadeIn (float dur=0.3f);
    void   fadeOut(float dur=0.3f);

    // ── Effective draw layer ──────────────────────────────────────
    // uiLayerBase is injected by UILayer::draw() before calling v->draw().
    // It maps to the owning UILayer's batch-layer band (HUD=1000, GAME_UI=2000,
    // OVERLAY=3000, DEBUG=4000).  Views not in a UILayer keep uiLayerBase=0.
    //
    // baseLayer() is the single source-of-truth for the batch layer submitted
    // by every quad in this view (shadow, bg, text, etc.).  All sub-elements
    // of one view MUST use the same baseLayer() value; intra-view ordering
    // (shadow < bg < text) is guaranteed by submission order + stable_sort.
    //
    // While dragging, +500 keeps this view on top of all siblings in the same
    // UILayer band without crossing into the next band (bands are 1000 wide).
    int uiLayerBase = 0;  // set by UILayer before draw(); 0 for Screen-based views
    int baseLayer() const { return uiLayerBase + (_dragging ? layer + 500 : layer); }

    // ── Geometry ──────────────────────────────────────────────────
    float cx() const { return x+w*0.5f; }
    float cy() const { return y+h*0.5f; }
    float innerX() const { return x+padding.left; }
    float innerY() const { return y+padding.top; }
    float innerW() const { return w-padding.left-padding.right; }
    float innerH() const { return h-padding.top-padding.bottom; }
    bool  contains(float tx,float ty) const {
        return tx>=x && tx<=x+w && ty>=y && ty<=y+h;
    }
    // Where a touch may land on this view (Layout::onTouch asks this before delivering it). The view's rectangle, unless a view widens it
    // (a dynamic Joystick takes a whole half of the screen).
    virtual bool hitTest(float tx,float ty) const { return contains(tx,ty); }

    // ── Core virtuals ─────────────────────────────────────────────
    virtual void draw();
    virtual bool onTouch    (float tx, float ty);
    virtual void onTouchUp  (float tx, float ty);
    virtual void onTouchMove(float tx, float ty);
    virtual void update     (float dt);

protected:
    void drawBackground();
    void drawGradientBackground();
    void drawShadow();
    void drawBorder();
    void drawGlass();
    void _drawCustomChild();  // renders _customChild inside the padded inner rect

    bool  lpTracking = false;
    float lpTimer    = 0.f;
    float lpDownX    = 0.f;
    float lpDownY    = 0.f;
    float prevDragX  = 0.f;
    float prevDragY  = 0.f;
    // Drag-to-move state
    bool  _dragging      = false;  // true while this view owns the current touch
    bool  _clampToParent = false;  // keep x,y inside screen bounds
    // Embedded child view (set via setCustomView)
    View* _customChild   = nullptr;
};

// ── VIEW_COVARIANT macro ──────────────────────────────────────────────────────
#define VIEW_COVARIANT(T) \
    T& setId(const std::string& s)  { View::setId(s);          return *this; } \
    T& setX(float v)                { View::setX(v);           return *this; } \
    T& setY(float v)                { View::setY(v);           return *this; } \
    T& setPos(float x,float y)      { View::setPos(x,y);       return *this; } \
    T& setPosition(float x,float y) { View::setPos(x,y);       return *this; } \
    T& setWidth(float v)            { View::setWidth(v);       return *this; } \
    T& setHeight(float v)           { View::setHeight(v);      return *this; } \
    T& setSize(float w,float h)     { View::setSize(w,h);      return *this; } \
    T& setWeight(float wt)          { View::setWeight(wt);     return *this; } \
    T& setLayoutGravity(int g)      { View::setLayoutGravity(g); return *this; } \
    T& setAnchor(int a,float mx=0.f,float my=0.f){ View::setAnchor(a,mx,my); return *this; } \
    T& clearAnchor()                { View::clearAnchor();     return *this; } \
    T& setBackgroundColor(Color c)  { View::setBackgroundColor(c); return *this; } \
    T& setBackgroundImage(GLuint t) { View::setBackgroundImage(t); return *this; } \
    T& setCornerRadius(float r)     { View::setCornerRadius(r); return *this; } \
    T& setAlpha(float a)            { View::setAlpha(a);       return *this; } \
    T& setVisible(bool v)           { View::setVisible(v);     return *this; } \
    T& setLayer(int l)              { View::setLayer(l);       return *this; } \
    T& GhostTouch(bool v = true)    { View::GhostTouch(v);     return *this; } \
    T& setFillWidth(bool f)         { View::setFillWidth(f);   return *this; } \
    T& setGlass(bool g)             { View::setGlass(g);       return *this; } \
    T& setDraggable(bool d,bool c=false){ View::setDraggable(d,c); return *this; } \
    T& setGradient(const Gradient& g){ View::setGradient(g);   return *this; } \
    T& clearGradient()              { View::clearGradient();   return *this; } \
    T& setScale(float s)            { View::setScale(s);       return *this; } \
    T& setScaleX(float s)           { View::setScaleX(s);      return *this; } \
    T& setScaleY(float s)           { View::setScaleY(s);      return *this; } \
    T& setRotation(float d)         { View::setRotation(d);    return *this; } \
    T& setShadow(Color c,float blur=14,float dx=0,float dy=4){ View::setShadow(c,blur,dx,dy); return *this; } \
    T& setShadowEnabled(bool e)     { View::setShadowEnabled(e); return *this; } \
    T& setBorder(Color c,float w=1) { View::setBorder(c,w);    return *this; } \
    T& setPadding(float a)          { View::setPadding(a);     return *this; } \
    T& setPadding(float v,float h)  { View::setPadding(v,h);   return *this; } \
    T& setPadding(float t,float r,float b,float l){ View::setPadding(t,r,b,l); return *this; } \
    T& setMargin(float a)           { View::setMargin(a);      return *this; } \
    T& setMargin(float v,float h_)  { View::setMargin(v,h_);   return *this; } \
    T& setMargin(float t,float r,float b,float l){ View::setMargin(t,r,b,l); return *this; } \
    T& setOnClick(std::function<void()> cb)              { View::setOnClick(cb);       return *this; } \
    T& setOnTouchDown(std::function<void(float,float)> cb){ View::setOnTouchDown(cb); return *this; } \
    T& setOnTouchUp(std::function<void(float,float)> cb)  { View::setOnTouchUp(cb);   return *this; } \
    T& setOnDrag(std::function<void(float,float)> cb)     { View::setOnDrag(cb);      return *this; } \
    T& setOnLongPress(std::function<void()> cb)           { View::setOnLongPress(cb); return *this; }

// Overlay views met during the draw of the screens (Layout::draw queues them, ScreenManager::draw draws them last).
namespace UIOverlay {
inline std::vector<View*>& queue()      { static std::vector<View*> q; return q; }
inline bool&               drawing()    { static bool d = false; return d; }
}
