#include "view/XmlInflater.h"
#include "core/FontCache.h"    // (EditText.h uses FONTS / TOUCH: these first)
#include "core/Touch.h"
#include "view/TextView.h"
#include "view/Button.h"
#include "view/ProgressBar.h"
#include "view/ImageView.h"
#include "view/ScrollView.h"
#include "view/Switch.h"
#include "view/Slider.h"
#include "view/Checkbox.h"
#include "view/EditText.h"
#include "view/Joystick.h"
#include "view/Layout.h"
#include "view/CardView.h"
#include "view/XmlUnits.h"
#include "loaders/XmlAttrs.h"
#include "core/FontCache.h"
#include "core/Dp.h"
#include "view/VectorRaster.h"
#include <map>

using namespace XmlAttrs;
using namespace XmlUnits;

static_assert(G_START == Gravity::START && G_END == Gravity::END && G_CENTER_H == Gravity::CENTER_HORIZONTAL &&
              G_TOP == Gravity::TOP && G_BOTTOM == Gravity::BOTTOM && G_CENTER_V == Gravity::CENTER_VERTICAL, "XmlUnits gravity bits must match view/View.h");

static_assert(Anchor::TOP_LEFT == 1 && Anchor::TOP_CENTER == 2 && Anchor::TOP_RIGHT == 3 && Anchor::CENTER_LEFT == 4 && Anchor::CENTER == 5 &&
              Anchor::CENTER_RIGHT == 6 && Anchor::BOTTOM_LEFT == 7 && Anchor::BOTTOM_CENTER == 8 && Anchor::BOTTOM_RIGHT == 9, "parseAnchor must match view/View.h");

namespace XmlUI {
namespace {

std::map<std::string, std::string>& themeColors() { static std::map<std::string, std::string> m; return m; }   // name -> "#RRGGBB"
std::map<std::string, std::string>& themeDimens() { static std::map<std::string, std::string> m; return m; }   // name -> "10dp"

// "@color/accent" -> the theme's text; anything else is returned unchanged. *missing is set for a token the theme does not define.
std::string resolveToken(const std::string& raw, const char* kind, std::map<std::string, std::string>& table, bool* missing) {
    const std::string prefix = std::string("@") + kind + "/";
    if (raw.compare(0, prefix.size(), prefix) != 0) return raw;
    auto it = table.find(raw.substr(prefix.size()));
    if (it == table.end()) { if (missing) *missing = true; return ""; }
    return it->second;
}

struct B {                                        // builder state
    const Options& opt;
    std::vector<std::unique_ptr<View>>& arena;
    void warn(const std::string& m) { if (opt.warnings) opt.warnings->push_back(m); }
};

// dp -> pixels: 1 dp = 2 AU (Alpha Units, core/Dp.h)
float toPx(const Dim& d) {
    switch (d.kind) {
        case DimKind::Match: return MATCH_PARENT;
        case DimKind::Wrap:  return WRAP_CONTENT;
        case DimKind::Px:    return d.value;
        case DimKind::Au:    return DP::px(d.value);
        case DimKind::Dp: case DimKind::Sp: return DP::px(d.value * 2.f);
        default: return 0.f;
    }
}
bool dimAttr(B& b, const MiniXml::Element& e, const char* key, float& out) {
    if (!has(e, key)) return false;
    bool missing = false;
    const std::string text = resolveToken(str(e, key), "dimen", themeDimens(), &missing);
    if (missing) { b.warn("line " + std::to_string(e.line) + ": unknown theme dimension '" + str(e, key) + "'"); return false; }
    Dim d = parseDim(text);
    if (d.kind == DimKind::Invalid) { b.warn("line " + std::to_string(e.line) + ": bad " + key + " '" + str(e, key) + "'"); return false; }
    out = toPx(d); return true;
}
bool colorAttr(B& b, const MiniXml::Element& e, const char* key, Color& out) {
    if (!has(e, key)) return false;
    float c[4];
    bool missing = false;
    const std::string text = resolveToken(str(e, key), "color", themeColors(), &missing);
    if (missing) { b.warn("line " + std::to_string(e.line) + ": unknown theme colour '" + str(e, key) + "'"); return false; }
    if (!parseColor(text, c)) { b.warn("line " + std::to_string(e.line) + ": bad colour " + key + " '" + str(e, key) + "'"); return false; }
    out = Color(c[0], c[1], c[2], c[3]); return true;
}

// A theme colour by name (Theme tokens), or `fallback` when the theme does not define it.
Color tokenColor(const char* name, Color fallback) {
    auto it = themeColors().find(name);
    float c[4];
    if (it == themeColors().end() || !parseColor(it->second, c)) return fallback;
    return Color(c[0], c[1], c[2], c[3]);
}

}   // namespace
bool isStyleFile(const std::string& name) { return name.size() > 4 && name.compare(name.size() - 4, 4, ".xml") == 0; }
bool applyStyleFile(View& v, const std::string& name, std::string* err);
namespace {

void applyCommon(B& b, const MiniXml::Element& e, View& v) {
    if (has(e, "style") && isStyleFile(str(e, "style"))) {            // a style file is the BASE look: the attributes below override it
        std::string serr;
        if (!applyStyleFile(v, str(e, "style"), &serr)) b.warn("line " + std::to_string(e.line) + ": style '" + str(e, "style") + "': " + serr);
    }
    if (has(e, "id")) v.id = idOf(str(e, "id"));
    float f;
    if (dimAttr(b, e, "width", f))  v.w = f;
    if (dimAttr(b, e, "height", f)) v.h = f;
    if (dimAttr(b, e, "margin", f))        v.margin = EdgeInsets(f);
    if (dimAttr(b, e, "marginTop", f))     v.margin.top = f;
    if (dimAttr(b, e, "marginBottom", f))  v.margin.bottom = f;
    if (dimAttr(b, e, "marginLeft", f))    v.margin.left = f;
    if (dimAttr(b, e, "marginRight", f))   v.margin.right = f;
    if (dimAttr(b, e, "padding", f))       v.padding = EdgeInsets(f);
    if (dimAttr(b, e, "paddingTop", f))    v.padding.top = f;
    if (dimAttr(b, e, "paddingBottom", f)) v.padding.bottom = f;
    if (dimAttr(b, e, "paddingLeft", f))   v.padding.left = f;
    if (dimAttr(b, e, "paddingRight", f))  v.padding.right = f;
    if (dimAttr(b, e, "cornerRadius", f))  v.cornerRadius = f;
    Color c; if (colorAttr(b, e, "bgColor", c)) v.bgColor = c;
    if (colorAttr(b, e, "borderColor", c)) { float bw = DP::px(2.f); dimAttr(b, e, "borderWidth", bw); v.setBorder(c, bw); }
    if (has(e, "shadow")) v.shadow.enabled = boolean(e, "shadow", false);
    if (has(e, "glass"))  v.glass = boolean(e, "glass", false);
    if (has(e, "alpha"))   v.alpha  = num(e, "alpha", 1.f);
    if (has(e, "visible")) v.visible = boolean(e, "visible", true);
    if (has(e, "ghostTouch")) v.ghostTouch = boolean(e, "ghostTouch", true);      // false: the view swallows the touch (it does not also drag the camera)
    if (has(e, "overlay")) v.overlay = boolean(e, "overlay", false);   // drawn above everything else and touched first (View::overlay)
    if (has(e, "weight"))  v.weight = num(e, "weight", 0.f);
    if (has(e, "layoutGravity")) { int g = parseGravity(str(e, "layoutGravity")); if (g) v.layoutGravity = g; }
    if (has(e, "anchor")) {
        const int a = parseAnchor(str(e, "anchor"));
        if (a < 0) b.warn("line " + std::to_string(e.line) + ": bad anchor '" + str(e, "anchor") + "'");
        else { float mx = 0.f, my = 0.f; dimAttr(b, e, "anchorX", mx); dimAttr(b, e, "anchorY", my); v.setAnchor(a, mx, my); }
    }
}

void hookClick(B& b, const MiniXml::Element& e, View& v) {
    if (!has(e, "onClick")) return;
    const std::string h = str(e, "onClick");
    std::function<void()> cb = b.opt.clickFactory ? b.opt.clickFactory(h, &v) : std::function<void()>();
    if (cb) v.onClick = cb; else b.warn("line " + std::to_string(e.line) + ": onClick '" + h + "' has no handler");
}

void buildChildren(B& b, const MiniXml::Element& e, Layout& parent);
void build(B& b, const MiniXml::Element& e, Layout& parent);

void applyLayoutAttrs(B& b, const MiniXml::Element& e, Layout& l, bool defaultHorizontal) {
    int o = has(e, "orientation") ? parseOrientation(str(e, "orientation")) : (defaultHorizontal ? 1 : 0);
    if (o < 0) { b.warn("line " + std::to_string(e.line) + ": bad orientation '" + str(e, "orientation") + "'"); o = 0; }
    l.orientation = o == 1 ? Orientation::HORIZONTAL : o == 2 ? Orientation::NONE : Orientation::VERTICAL;
    float f; if (dimAttr(b, e, "spacing", f)) l.spacing = f;
    if (has(e, "autoSize")) l.autoSize = boolean(e, "autoSize", false);
}

void buildOne(B& b, const MiniXml::Element& e, Layout& parent) {
    if (ieq(e.name, "LinearLayout") || ieq(e.name, "Layout") || ieq(e.name, "FrameLayout")) {
        auto l = std::make_unique<Layout>();
        l->w = MATCH_PARENT; l->h = WRAP_CONTENT;
        if (ieq(e.name, "FrameLayout")) l->orientation = Orientation::NONE;
        else applyLayoutAttrs(b, e, *l, /*defaultHorizontal=*/true);
        applyCommon(b, e, *l);
        Layout* raw = l.get(); b.arena.push_back(std::move(l)); parent.add(raw);
        buildChildren(b, e, *raw);
    }
    else if (ieq(e.name, "CardView") || ieq(e.name, "Card")) {
        auto l = std::make_unique<CardView>();
        applyLayoutAttrs(b, e, *l, /*defaultHorizontal=*/false);       // a card stacks its children (vertical) unless told otherwise
        applyCommon(b, e, *l);
        Color c; float f;
        if (colorAttr(b, e, "cardBackgroundColor", c)) l->bgColor = c;
        if (colorAttr(b, e, "strokeColor", c)) { float sw = DP::px(1.f); dimAttr(b, e, "strokeWidth", sw); l->setBorder(c, sw); }
        if (dimAttr(b, e, "contentPadding", f)) l->setPadding(f);
        if (dimAttr(b, e, "elevation", f)) l->setElevation(f);
        hookClick(b, e, *l);
        Layout* raw = l.get(); b.arena.push_back(std::move(l)); parent.add(raw);
        buildChildren(b, e, *raw);
    }
    else if (ieq(e.name, "TextView")) {
        auto t = std::make_unique<TextView>();
        applyCommon(b, e, *t);
        t->text = str(e, "text");
        Color c; if (colorAttr(b, e, "textColor", c)) t->textColor = c;
        if (has(e, "textSize")) {
            Dim d = parseDim(str(e, "textSize"));
            if (d.kind == DimKind::Invalid || d.kind == DimKind::Match || d.kind == DimKind::Wrap) b.warn("line " + std::to_string(e.line) + ": bad textSize '" + str(e, "textSize") + "'");
            else t->font = FontCache::get().sp(d.kind == DimKind::Au || d.kind == DimKind::Px ? d.value : d.value * 2.f);   // sp -> font AU (14sp = the 28-AU body font)
        }
        const int g = has(e, "gravity") ? parseGravity(str(e, "gravity")) : 0;
        if (g & G_CENTER_H) t->align = Align::CENTER; else if (g & G_END) t->align = Align::RIGHT;
        t->wrap = boolean(e, "wrap", t->w != WRAP_CONTENT);
        (void)parseTextStyle(str(e, "textStyle"));                      // accepted; one font file only
        View* raw = t.get(); b.arena.push_back(std::move(t)); parent.add(raw);
    }
    else if (ieq(e.name, "Button")) {
        auto bt = std::make_unique<Button>();
        applyCommon(b, e, *bt);
        bt->label = str(e, "text");
        Color c; if (colorAttr(b, e, "textColor", c)) bt->textColor = c;
        if (colorAttr(b, e, "bgColor", c)) {                            // Button draws colorNormal / colorPressed, not View::bgColor
            bt->colorNormal = c; bt->colorPressed = Color(c.r * 0.7f, c.g * 0.7f, c.b * 0.7f, c.a); bt->bgColor = Color::TRANSPARENT;
        }
        if (has(e, "style") && !isStyleFile(str(e, "style"))) {         // the game's two looks (a style FILE was applied by applyCommon)
            Color outline; const bool hasOutline = colorAttr(b, e, "outline", outline);
            if (!applyButtonStyle(*bt, str(e, "style"), hasOutline ? &outline : nullptr))
                b.warn("line " + std::to_string(e.line) + ": unknown Button style '" + str(e, "style") + "' (glass|accent)");
            Color tc; if (colorAttr(b, e, "textColor", tc)) bt->textColor = tc;     // an explicit textColor still wins
        }
        if (has(e, "bgImage")) {                                        // the button's picture (e.g. the sprint icon)
            ImageView tmp;
            if (!b.opt.imageLoader) b.warn("line " + std::to_string(e.line) + ": Button alpha:bgImage needs Options::imageLoader");
            else if (b.opt.imageLoader(tmp, str(e, "bgImage")) && tmp.texture) { bt->setBackgroundImage(tmp.texture); tmp.forgetTexture(); }   // the button keeps the texture
            else b.warn("line " + std::to_string(e.line) + ": image '" + str(e, "bgImage") + "' could not be loaded");
        }
        hookClick(b, e, *bt);
        View* raw = bt.get(); b.arena.push_back(std::move(bt)); parent.add(raw);
    }
    else if (ieq(e.name, "ImageView")) {
        auto iv = std::make_unique<ImageView>();
        applyCommon(b, e, *iv);
        if (has(e, "scaleType")) {
            const std::string s = str(e, "scaleType");
            iv->scaleType = ieq(s, "centerCrop") ? ScaleType::CENTER_CROP : ieq(s, "fitXY") ? ScaleType::FIT_XY : ieq(s, "fitInside") ? ScaleType::FIT_INSIDE
                          : ieq(s, "center") ? ScaleType::CENTER : ieq(s, "topLeft") ? ScaleType::TOP_LEFT : ScaleType::FIT_CENTER;
        }
        iv->draggable = boolean(e, "draggable", false);
        if (has(e, "src")) {
            if (!b.opt.imageLoader) b.warn("line " + std::to_string(e.line) + ": ImageView alpha:src needs Options::imageLoader");
            else if (!b.opt.imageLoader(*iv, str(e, "src"))) b.warn("line " + std::to_string(e.line) + ": image '" + str(e, "src") + "' could not be loaded");
        }
        View* raw = iv.get(); b.arena.push_back(std::move(iv)); parent.add(raw);
    }
    else if (ieq(e.name, "ScrollView")) {
        auto sv = std::make_unique<ScrollView>();
        applyCommon(b, e, *sv);
        applyLayoutAttrs(b, e, sv->content, /*defaultHorizontal=*/false);
        float f; if (dimAttr(b, e, "padding", f)) sv->content.padding = EdgeInsets(f);   // the padding is the CONTENT's (the scroll view itself has none)
        sv->padding = EdgeInsets();
        ScrollView* raw = sv.get(); b.arena.push_back(std::move(sv)); parent.add(raw);
        buildChildren(b, e, raw->content);                              // the scrolled content
    }
    else if (ieq(e.name, "Switch")) {
        auto sw = std::make_unique<Switch>();
        applyCommon(b, e, *sw);
        Color c;
        if (colorAttr(b, e, "trackOn", c))  sw->trackOn = c;
        if (colorAttr(b, e, "trackOff", c)) sw->trackOff = c;
        sw->setValueSilent(boolean(e, "checked", false));
        View* raw = sw.get(); b.arena.push_back(std::move(sw)); parent.add(raw);
    }
    else if (ieq(e.name, "Slider")) {
        auto sl = std::make_unique<Slider>();
        applyCommon(b, e, *sl);
        sl->minVal = num(e, "min", 0.f);
        sl->maxVal = num(e, "max", 1.f);
        Color c;
        if (colorAttr(b, e, "trackColor", c))  sl->trackColor = c;
        if (colorAttr(b, e, "fillColor", c))   sl->fillColor = c;
        if (colorAttr(b, e, "fillColor2", c))  sl->fillColor2 = c;
        if (colorAttr(b, e, "thumbColor", c))  sl->thumbColor = c;
        sl->setValueSilent(num(e, "value", sl->minVal));
        View* raw = sl.get(); b.arena.push_back(std::move(sl)); parent.add(raw);
    }
    else if (ieq(e.name, "Checkbox")) {
        auto cb = std::make_unique<Checkbox>();
        applyCommon(b, e, *cb);
        cb->label = str(e, "text");
        Color c; if (colorAttr(b, e, "textColor", c)) cb->labelColor = c;
        cb->setValue(boolean(e, "checked", false), false);
        View* raw = cb.get(); b.arena.push_back(std::move(cb)); parent.add(raw);
    }
    else if (ieq(e.name, "EditText")) {
        auto et = std::make_unique<EditText>();
        applyCommon(b, e, *et);
        if (has(e, "hint")) et->setHint(str(e, "hint"));
        if (has(e, "text")) et->setText(str(e, "text"));
        View* raw = et.get(); b.arena.push_back(std::move(et)); parent.add(raw);
    }
    else if (ieq(e.name, "Joystick")) {
        auto js = std::make_unique<Joystick>();
        applyCommon(b, e, *js);
        float f; Color c;
        if (dimAttr(b, e, "outerRadius", f)) js->outerR = f;
        if (dimAttr(b, e, "knobRadius", f))  js->knobR = f;
        if (colorAttr(b, e, "outerColor", c))       js->outerColor = c;
        if (colorAttr(b, e, "outerBorderColor", c)) js->outerBorderColor = c;
        if (colorAttr(b, e, "knobColorIdle", c))    js->knobColorIdle = c;
        if (colorAttr(b, e, "knobColorActive", c))  js->knobColorActive = c;
        if (has(e, "dynamic")) js->dynamic = boolean(e, "dynamic", false);              // true: the stick jumps to a touch on its half of the screen
        if (has(e, "outerImage")) js->setOuterImage(str(e, "outerImage").c_str());     // an asset path; a missing file keeps the drawn disc
        if (has(e, "knobImage"))  js->setKnobImage(str(e, "knobImage").c_str());       // e.g. the fire button picture
        if (!has(e, "width"))  js->w = js->outerR * 2.f;               // a stick is its outer disc unless sized explicitly
        if (!has(e, "height")) js->h = js->outerR * 2.f;
        View* raw = js.get(); b.arena.push_back(std::move(js)); parent.add(raw);
    }
    else if (ieq(e.name, "ProgressBar")) {
        auto pb = std::make_unique<ProgressBar>();
        applyCommon(b, e, *pb);
        Color c;
        if (colorAttr(b, e, "trackColor", c)) pb->trackColor = c;
        if (colorAttr(b, e, "fillColor", c))  pb->fillColor = c;
        if (colorAttr(b, e, "fillColor2", c)) pb->fillColor2 = c;
        if (has(e, "animated")) pb->animated = boolean(e, "animated", true);
        pb->setProgress(num(e, "progress", 0.f), 0.f);
        View* raw = pb.get(); b.arena.push_back(std::move(pb)); parent.add(raw);
    }
    else b.warn("line " + std::to_string(e.line) + ": <" + e.name + "> is not supported yet (skipped with its children)");
}

// One element = one view (a container builds its children inside). Its <Script> children are the scripts that run on THAT view.
void build(B& b, const MiniXml::Element& e, Layout& parent) {
    if (ieq(e.name, "Script")) return;                 // handled with the element it sits in (or by the canvas node, when it is the canvas' own)
    const size_t before = b.arena.size();
    buildOne(b, e, parent);
    if (b.arena.size() == before) return;              // unsupported element: nothing to attach to
    View* v = b.arena[before].get();                   // the element's own view is the first one it appended (children come after)
    for (const auto& c : e.children) {
        if (!ieq(c.name, "Script")) continue;
        const std::string src = str(c, "src");
        if (src.empty()) { b.warn("line " + std::to_string(c.line) + ": <Script> without alpha:src"); continue; }
        if (b.opt.scripts) b.opt.scripts->push_back({v, src, c.line});
    }
}

void buildChildren(B& b, const MiniXml::Element& e, Layout& parent) { for (const auto& c : e.children) build(b, c, parent); }

} // namespace



bool loadTheme(const char* xml, size_t n, std::string& err) {
    MiniXml::Document doc;
    if (!doc.parse(xml, n, err)) return false;
    themeColors().clear(); themeDimens().clear();
    for (const auto& c : doc.root.children) {
        const std::string name = str(c, "name");
        if (name.empty()) continue;
        if (ieq(c.name, "Color")) themeColors()[name] = str(c, "value");
        else if (ieq(c.name, "Dimen")) themeDimens()[name] = str(c, "value");
    }
    return true;
}

bool inflateInto(Screen& screen, std::vector<std::unique_ptr<View>>& arena, const char* xml, size_t n, const Options& opt, std::string& err) {
    MiniXml::Document doc;
    if (!doc.parse(xml, n, err)) return false;
    screen.clear();
    arena.clear();
    B b{opt, arena};
    const MiniXml::Element& root = doc.root;
    if (!ieq(root.name, "Canvas") && !ieq(root.name, "AlphaUI")) b.warn("root element is <" + root.name + ">, expected <Canvas>");
    if (has(root, "renderMode") && !ieq(str(root, "renderMode"), "ScreenSpaceOverlay") && !(opt.worldSpace && ieq(str(root, "renderMode"), "WorldSpace")))
        b.warn("renderMode '" + str(root, "renderMode") + "' is not supported: a canvas is a ScreenSpaceOverlay");
    applyLayoutAttrs(b, root, screen, /*defaultHorizontal=*/false);
    screen.x = 0; screen.y = 0; screen.w = MATCH_PARENT; screen.h = MATCH_PARENT;
    const std::string keepName = screen.name;
    applyCommon(b, root, screen);
    screen.name = keepName;
    screen.modal = boolean(root, "modal", false);      // an overlay canvas that swallows every touch while it is visible
    // a Screen is laid out against the screen rectangle; a world canvas is a panel: give it alpha:width / alpha:height, else a fifth / eighth of the screen
    if (screen.w == MATCH_PARENT) screen.w = opt.worldSpace ? DP::screenW * 0.2f  : DP::screenW;
    if (screen.h == MATCH_PARENT) screen.h = opt.worldSpace ? DP::screenH * 0.125f : DP::screenH;
    buildChildren(b, root, screen);
    screen.layout();
    return true;
}


bool applyButtonStyle(Button& bt, const std::string& st, const Color* outlineIn) {
    if (isStyleFile(st)) return applyStyleFile(bt, st, nullptr);
    const float stroke = DP::px(2.f);
    if (ieq(st, "glass")) {
        const Color outline = outlineIn ? *outlineIn : tokenColor("stroke", Color(1.f, 1.f, 1.f, 0.16f));
        bt.colorNormal = tokenColor("glass", Color(0.043f, 0.071f, 0.125f, 0.58f));
        bt.colorPressed = tokenColor("glassHi", Color(0.08f, 0.08f, 0.13f, 0.72f));
        bt.textColor = tokenColor("text", Color::WHITE);
        bt.useGradient = false;
        if (outlineIn) bt.setBorder(outline, stroke); else bt.border.width = 0.f;      // no border unless an explicit outline colour is given
    } else if (ieq(st, "accent")) {
        bt.setGradient(tokenColor("accent", Color::hex(0xFF7A1A)), tokenColor("accentAlt", Color::hex(0xFF2E63)));
        bt.textColor = Color::WHITE;
        bt.border.width = 0.f;
    } else return false;
    bt.styleName.clear();
    bt.shadow.enabled = false;
    MARK_DIRTY;
    return true;
}


// ── style files ─────────────────────────────────────────────────────────────
namespace {

StyleLoaders& styleLoaders() { static StyleLoaders l; return l; }

struct VecPath {
    VectorRaster::Path path;
    VectorRaster::Fill fill; bool hasFill = false;
    VectorRaster::Color4 strokeColor; float strokeWidth = 0.f; bool hasStroke = false;
};

struct StyleDef {
    bool hasBg = false;        Color bg;
    bool hasRadius = false;    float radius = 0.f;
    bool hasGradient = false;  Color g0, g1; Gradient::Type gtype = Gradient::Type::LINEAR_V; float gangle = 90.f;
    bool hasStroke = false;    Color strokeColor; float strokeWidth = 0.f;
    bool hasShadow = false;    Color shadowColor; float blur = 0.f, dx = 0.f, dy = 0.f;
    bool hasPressed = false;   Color pressed;
    bool hasText = false;      Color text;
    bool hasPadding = false;   EdgeInsets padding;
    bool hasOpacity = false;   float opacity = 1.f;
    bool hasVector = false;    float vpW = 0.f, vpH = 0.f; int pxW = 0, pxH = 0; std::vector<VecPath> paths;
    unsigned int texture = 0; bool textureTried = false;
};

std::map<std::string, StyleDef>& styleCache() { static std::map<std::string, StyleDef> m; return m; }

VectorRaster::Color4 toC4(const Color& c, float extraAlpha = 1.f) { return {c.r, c.g, c.b, c.a * extraAlpha}; }

bool parseStyle(const std::string& text, StyleDef& d, std::string& err) {
    MiniXml::Document doc;
    if (!doc.parse(text.data(), text.size(), err)) return false;
    Options none; std::vector<std::unique_ptr<View>> arena; B b{none, arena};
    std::vector<std::string> warns; none.warnings = nullptr;
    const MiniXml::Element* root = &doc.root;
    auto handle = [&](const MiniXml::Element& e) -> bool {
        Color c; float f;
        if (ieq(e.name, "background") || ieq(e.name, "solid")) {
            if (colorAttr(b, e, "color", c)) { d.hasBg = true; d.bg = c; }
            if (dimAttr(b, e, "cornerRadius", f) || dimAttr(b, e, "radius", f)) { d.hasRadius = true; d.radius = f; }
        } else if (ieq(e.name, "corners")) {
            if (dimAttr(b, e, "radius", f)) { d.hasRadius = true; d.radius = f; }
        } else if (ieq(e.name, "gradient")) {
            Color a, z;
            if (colorAttr(b, e, "startColor", a) && colorAttr(b, e, "endColor", z)) {
                d.hasGradient = true; d.g0 = a; d.g1 = z;
                const std::string t = str(e, "type", "linear");
                d.gangle = num(e, "angle", 90.f);
                if (ieq(t, "radial")) d.gtype = Gradient::Type::RADIAL;
                else if (d.gangle == 0.f) d.gtype = Gradient::Type::LINEAR_H;
                else if (d.gangle == 90.f) d.gtype = Gradient::Type::LINEAR_V;
                else d.gtype = Gradient::Type::LINEAR_ANGLE;
            }
        } else if (ieq(e.name, "stroke")) {
            float w = DP::px(2.f); dimAttr(b, e, "width", w);
            if (w > 0.f && colorAttr(b, e, "color", c)) { d.hasStroke = true; d.strokeColor = c; d.strokeWidth = w; }
        } else if (ieq(e.name, "shadow")) {
            if (colorAttr(b, e, "color", c)) { d.hasShadow = true; d.shadowColor = c; d.blur = DP::px(6.f); d.dx = 0.f; d.dy = DP::px(2.f);
                dimAttr(b, e, "blur", d.blur); dimAttr(b, e, "dx", d.dx); dimAttr(b, e, "dy", d.dy); }
        } else if (ieq(e.name, "pressed")) {
            if (colorAttr(b, e, "color", c)) { d.hasPressed = true; d.pressed = c; }
        } else if (ieq(e.name, "text")) {
            if (colorAttr(b, e, "color", c)) { d.hasText = true; d.text = c; }
        } else if (ieq(e.name, "padding")) {
            d.hasPadding = true;
            if (dimAttr(b, e, "all", f) || dimAttr(b, e, "value", f)) d.padding = EdgeInsets(f);
            if (dimAttr(b, e, "left", f))   d.padding.left = f;
            if (dimAttr(b, e, "top", f))    d.padding.top = f;
            if (dimAttr(b, e, "right", f))  d.padding.right = f;
            if (dimAttr(b, e, "bottom", f)) d.padding.bottom = f;
        } else if (ieq(e.name, "opacity")) {
            d.hasOpacity = true; d.opacity = num(e, "value", 1.f);
        } else if (ieq(e.name, "vector")) {
            d.hasVector = true;
            d.vpW = num(e, "viewportWidth", 100.f); d.vpH = num(e, "viewportHeight", 100.f);
            if (d.vpW <= 0.f || d.vpH <= 0.f) { err = "vector: viewportWidth / viewportHeight must be > 0"; return false; }
            float pw = d.vpW, ph = d.vpH;                                   // the bitmap's size: the view size given, else the viewport itself
            if (has(e, "width"))  { float x; if (dimAttr(b, e, "width", x))  pw = x; }
            if (has(e, "height")) { float x; if (dimAttr(b, e, "height", x)) ph = x; }
            const float q = std::max(0.25f, num(e, "quality", 1.f));
            d.pxW = std::min(512, std::max(8, (int)(pw * q + 0.5f)));
            d.pxH = std::min(512, std::max(8, (int)(ph * q + 0.5f)));
            for (const MiniXml::Element& pe : e.children) {
                if (!ieq(pe.name, "path")) continue;
                VecPath vp;
                std::string perr;
                if (!VectorRaster::parsePathData(str(pe, "pathData"), vp.path, perr)) { err = "path line " + std::to_string(pe.line) + ": " + perr; return false; }
                Color fc, fc2, sc;
                if (colorAttr(b, pe, "fillColor", fc)) {
                    vp.hasFill = true;
                    const float fa = num(pe, "fillAlpha", 1.f);
                    vp.fill.c0 = toC4(fc, fa);
                    if (colorAttr(b, pe, "fillColor2", fc2)) { vp.fill.c1 = toC4(fc2, fa); vp.fill.gradient = true; vp.fill.angleDeg = num(pe, "fillAngle", 90.f); }
                    vp.fill.evenOdd = ieq(str(pe, "fillType"), "evenOdd");
                }
                if (colorAttr(b, pe, "strokeColor", sc)) {
                    vp.strokeColor = toC4(sc, num(pe, "strokeAlpha", 1.f));
                    vp.strokeWidth = num(pe, "strokeWidth", 1.f);
                    vp.hasStroke = vp.strokeWidth > 0.f;
                }
                d.paths.push_back(std::move(vp));
            }
        } else if (ieq(e.name, "path")) {
            err = "<path> belongs inside <vector>"; return false;
        }
        return true;
    };
    if (ieq(root->name, "vector") || ieq(root->name, "shape")) return handle(*root);      // the file IS one vector / shape
    for (const MiniXml::Element& e : root->children) if (!handle(e)) return false;
    return true;
}

unsigned int vectorTexture(StyleDef& d) {
    if (d.textureTried) return d.texture;
    d.textureTried = true;
    if (!styleLoaders().makeTexture) return 0;
    VectorRaster::Bitmap bmp(d.pxW, d.pxH);
    const float sx = (float)d.pxW / d.vpW, sy = (float)d.pxH / d.vpH;
    for (const VecPath& p : d.paths) {
        if (p.hasFill) VectorRaster::fillPath(bmp, p.path, p.fill, sx, sy);
        if (p.hasStroke) VectorRaster::strokePath(bmp, p.path, p.strokeColor, p.strokeWidth, sx, sy);
    }
    d.texture = styleLoaders().makeTexture(bmp.rgba.data(), bmp.w, bmp.h);
    return d.texture;
}

}  // namespace

void setStyleLoaders(StyleLoaders loaders) { styleLoaders() = std::move(loaders); styleCache().clear(); }

bool applyStyleFile(View& v, const std::string& name, std::string* err) {
    auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
    if (v.styleName == name) return true;
    auto it = styleCache().find(name);
    if (it == styleCache().end()) {
        if (!styleLoaders().readText) return fail("style files are not available (no loader)");
        std::string text, perr;
        if (!styleLoaders().readText("Styles/" + name, text)) return fail("Styles/" + name + " not found");
        StyleDef d;
        if (!parseStyle(text, d, perr)) return fail(perr);
        it = styleCache().emplace(name, std::move(d)).first;
    }
    StyleDef& d = it->second;

    // reset everything a style controls, then apply this one
    v.bgTexture = 0; v.gradient.type = Gradient::Type::NONE; v.border.width = 0.f; v.shadow.enabled = false;
    Button* bt = dynamic_cast<Button*>(&v);
    if (bt) { bt->useGradient = false; bt->bgColor = Color::TRANSPARENT; }
    if (d.hasRadius) v.cornerRadius = d.radius;
    if (d.hasBg) {
        if (bt) { bt->colorNormal = d.bg; bt->colorPressed = d.hasPressed ? d.pressed : Color(d.bg.r * 0.7f, d.bg.g * 0.7f, d.bg.b * 0.7f, d.bg.a); }
        else v.bgColor = d.bg;
    } else if (bt) { bt->colorNormal = Color::TRANSPARENT; bt->colorPressed = d.hasPressed ? d.pressed : Color(0.f, 0.f, 0.f, 0.25f); }
    else v.bgColor = Color::TRANSPARENT;
    if (d.hasGradient) {
        if (bt && d.gtype != Gradient::Type::RADIAL) bt->setGradient(d.g0, d.g1);          // a Button's own vertical gradient
        else { Gradient g; g.type = d.gtype; g.angle = d.gangle; g.stops.push_back({d.g0, 0.f}); g.stops.push_back({d.g1, 1.f}); v.gradient = g; }
    }
    if (d.hasStroke) { v.border.color = d.strokeColor; v.border.width = d.strokeWidth; }
    if (d.hasShadow) { v.shadow.enabled = true; v.shadow.color = d.shadowColor; v.shadow.blur = d.blur; v.shadow.dx = d.dx; v.shadow.dy = d.dy; }
    if (d.hasPadding) v.padding = d.padding;
    if (d.hasOpacity) v.alpha = d.opacity;
    if (d.hasText) {
        if (bt) bt->textColor = d.text;
        else if (auto* tv = dynamic_cast<TextView*>(&v)) tv->textColor = d.text;
    }
    if (d.hasVector) { const unsigned int t = vectorTexture(d); if (t) v.bgTexture = t; }
    v.styleName = name;
    MARK_DIRTY;
    return true;
}

} // namespace XmlUI
