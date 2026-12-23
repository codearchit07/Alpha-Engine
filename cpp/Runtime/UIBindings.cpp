// =============================================================================
// Runtime/UIBindings.cpp — GetComponent<T>("id") for GScript.
//
//   public class Example : NodeScript {
//       Button srtbtn;
//       TextView lvtxt;
//       public override void Awake() {
//           srtbtn = GetComponent<Button>("btn-id");
//           lvtxt  = GetComponent<TextView>("txt-id");
//       }
//       public override void Update(float dt) {
//           if (srtbtn.ConsumeClick()) { lvtxt.Text = "clicked"; }
//       }
//   }
//
// HOW IT WORKS
//   GetComponent<T>(id) (NodeScript, ScriptBridge.cpp) lowers to UI.Find(id, "T"). Find looks the id up in
//   every registered screen (current first), checks the view really is a T, and hands the script a
//   typed handle. The handle is the View* itself: every screen is a static object, so a view
//   outlives its script (a screen rebuild clear()s and re-adds children but never frees them).
//   An unknown id or a wrong type logs a warning and returns null — check for null if the id is optional.
//
// EVENTS ARE POLLED, not callbacks:  btn.ConsumeClick()  /  sw.ConsumeChanged()  return true ONCE per
//   event (like Input.ConsumeJump). The counters live in View (bumped where the click/change is
//   dispatched), so they keep counting through UI rebuilds that replace the native callbacks.
//
// Everything here runs on the game thread inside the update lock, the same place scripts always run.
// =============================================================================
#include "ScriptAPI.h"
#include "ScriptBindings.h"
#include "ScriptComponent.h"
#include "ui/AlphaUI.h"   // master UI include: every view class, SCREENS, TOAST
#include "ui/UIUnit.h"    // class UI: UI::height() / UI::scale() (Alpha Unit facade)
#include "Runtime/SceneUi.h"   // SceneUi::setImage
#include "view/XmlInflater.h"   // XmlUI::applyButtonStyle
#include "render/RenderAPI.h"    // API_getShadowMapTexture
#include <string>

#undef  TAG
#define TAG "UIBindings"
#undef  LOGW
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGW(...) Log_write(ANDROID_LOG_WARN, TAG, __VA_ARGS__)

namespace {

using ScriptAPI::Type;
using ScriptAPI::Call;

// The VM carries a native handle as a Node3D* (opaque tag); for UI classes the pointee is a View.
inline View* V(Call& c) { return reinterpret_cast<View*>(c.Self()); }
inline Node3D* H(View* v) { return reinterpret_cast<Node3D*>(v); }

template <class T> bool is(View* v) { return dynamic_cast<T*>(v) != nullptr; }

bool typeMatches(View* v, const std::string& t) {
    if (t == "View" || t == "Layout" || t == "Screen") return t == "View" || is<Layout>(v);
    if (t == "Button")      return is<Button>(v);
    if (t == "TextView")    return is<TextView>(v);
    if (t == "EditText")    return is<EditText>(v);
    if (t == "Switch")      return is<Switch>(v);
    if (t == "Checkbox")    return is<Checkbox>(v);
    if (t == "Slider")      return is<Slider>(v);
    if (t == "ProgressBar") return is<ProgressBar>(v);
    if (t == "ImageView")   return is<ImageView>(v);
    if (t == "ScrollView")  return is<ScrollView>(v);
    if (t == "CardView")    return is<CardView>(v);
    if (t == "Joystick")    return is<Joystick>(v);
    return false;
}

// Methods every view class gets (ids / visibility / click polling).
void bindCommon(const char* cls) {
    using ScriptAPI::BindMethod;
    BindMethod(cls, "Id",          Type::String, {}, [](Call& c) { c.ReturnString(V(c)->id); });
    BindMethod(cls, "get_Visible", Type::Bool,   {}, [](Call& c) { c.ReturnBool(V(c)->isVisible()); });
    BindMethod(cls, "set_Visible", Type::Void,   {{Type::Bool, "value"}}, [](Call& c) { V(c)->setVisible(c.GetBool(0)); });
    BindMethod(cls, "SetAlpha",    Type::Void,   {{Type::Float, "a"}}, [](Call& c) { V(c)->setAlpha(c.GetFloat(0)); });
    // Overlay: drawn above everything else on the screen and touched first (alpha:overlay in XML)
    BindMethod(cls, "get_Overlay", Type::Bool,   {}, [](Call& c) { c.ReturnBool(V(c)->overlay); });
    BindMethod(cls, "set_Overlay", Type::Void,   {{Type::Bool, "value"}}, [](Call& c) { V(c)->overlay = c.GetBool(0); MARK_DIRTY; });
    // toggle state kept current by the screen that owns the toggle (sprint, scope ...)
    BindMethod(cls, "get_On", Type::Bool, {}, [](Call& c) { c.ReturnBool(V(c)->stateOn); });
    // size in pixels (use UI.Dp(x) to get density-independent sizes)
    BindMethod(cls, "SetSize", Type::Void, {{Type::Float, "w"}, {Type::Float, "h"}}, [](Call& c) { V(c)->setSize(c.GetFloat(0), c.GetFloat(1)); });
    // NodeObject members (a View IS a NodeObject; Component.Self is typed NodeObject): Name / Active / TypeName, same as on a Node3D.
    BindMethod(cls, "get_Name",     Type::String, {}, [](Call& c) { c.ReturnString(V(c)->GetName()); });
    BindMethod(cls, "set_Name",     Type::Void,   {{Type::String, "value"}}, [](Call& c) { V(c)->SetName(c.GetString(0).c_str()); });
    BindMethod(cls, "get_Active",   Type::Bool,   {}, [](Call& c) { c.ReturnBool(V(c)->IsActive()); });
    BindMethod(cls, "set_Active",   Type::Void,   {{Type::Bool, "value"}}, [](Call& c) { V(c)->SetActive(c.GetBool(0)); });
    BindMethod(cls, "get_TypeName", Type::String, {}, [](Call& c) { c.ReturnString(V(c)->type->name); });
    // view.GetComponent("Foo") / GetComponents("Foo"): script classes (this view's first, then the scene's) and Camera3D; a view has no 3D node.
    BindMethod(cls, "GetComponent",  Type::Any, {{Type::String, "type"}}, [](Call& c) { ScriptBindings::FindComponentFor(V(c), c); });
    BindMethod(cls, "GetComponents", Type::Any, {{Type::String, "type"}}, [](Call& c) { ScriptBindings::FindComponentsFor(V(c), c); });
    // view.AttachComponent("Foo"): a script class on this view, like on a node. (The view IS a NodeObject.)
    BindMethod(cls, "AttachComponent", Type::Any, {{Type::String, "type"}}, [](Call& c) {
        ScriptHandle h = ::AttachComponentTo(V(c), c.GetString(0));
        if (h.isValid()) c.ReturnScript(h);
        else { LOGW("AttachComponent<%s>(): '%s' is not a loaded script class", c.GetString(0).c_str(), c.GetString(0).c_str()); c.ReturnNode(nullptr); }
    });
    // true ONCE per tap/click since the last call
    BindMethod(cls, "ConsumeClick", Type::Bool, {}, [](Call& c) {
        View* v = V(c);
        if (v->clickCount > 0) { v->clickCount--; c.ReturnBool(true); } else c.ReturnBool(false);
    });
}
void bindChanged(const char* cls) {
    ScriptAPI::BindMethod(cls, "ConsumeChanged", Type::Bool, {}, [](Call& c) {
        View* v = V(c);
        if (v->changedCount > 0) { v->changedCount = 0; c.ReturnBool(true); } else c.ReturnBool(false);
    });
}

} // namespace

namespace ScriptBindings {

void RegisterUIAPI() {
    using ScriptAPI::BindMethod;
    using ScriptAPI::BindStatic;

    // UI.Find(id, type) — what GetComponent<T>(id) lowers to. Returns the typed handle, or null.
    BindStatic("UI", "Find", Type::Any, {{Type::String, "id"}, {Type::String, "type"}}, [](Call& c) {
        const std::string id = c.GetString(0), type = c.GetString(1);
        View* v = SCREENS.findViewByIdAnywhere(id);
        if (!v)                         { LOGW("GetComponent<%s>(\"%s\"): no view with that id", type.c_str(), id.c_str()); c.ReturnNode(nullptr); return; }
        if (!typeMatches(v, type))      { LOGW("GetComponent<%s>(\"%s\"): the view exists but is not a %s", type.c_str(), id.c_str(), type.c_str()); c.ReturnNode(nullptr); return; }
        c.ReturnObject(type.c_str(), H(v));
    });
    BindStatic("UI", "Push",  Type::Void, {{Type::String, "screen"}}, [](Call& c) { SCREENS.push(c.GetString(0)); });
    BindStatic("UI", "Pop",   Type::Void, {},                         [](Call&)   { SCREENS.pop(); });
    // How far the hip-fire crosshair opens, 0..1, on top of the walking spread (the HUD smooths it); a weapon script sets it
    // UI.Dp(x): x density-independent units ("Alpha Units") in pixels on this screen
    BindStatic("UI", "Dp", Type::Float, {{Type::Float, "x"}}, [](Call& c) { c.ReturnFloat(AU(c.GetFloat(0))); });
    // UI.ScreenHeight(): the screen's height in pixels (a crosshair as wide as a bullet spread needs the pixels per radian)
    BindStatic("UI", "ScreenHeight", Type::Float, {}, [](Call& c) { c.ReturnFloat(UI::height() * UI::scale()); });
    BindStatic("UI", "Toast", Type::Void, {{Type::String, "message"}}, [](Call& c) { TOAST.show(c.GetString(0)); });
    BindStatic("UI", "CurrentScreen", Type::String, {}, [](Call& c) {
        Screen* s = SCREENS.current(); c.ReturnString(s ? s->name : std::string());
    });

    for (const char* cls : {"View", "Layout", "Button", "TextView", "EditText", "Switch", "Checkbox",
                            "Slider", "ProgressBar", "ImageView", "ScrollView", "Joystick", "CardView"})
        bindCommon(cls);

    // ── Joystick (move stick, fire stick): axes are -1..1 (screen-Y down = +Y), Held = a finger is on it ──
    BindMethod("Joystick", "AxisX", Type::Float, {}, [](Call& c) { c.ReturnFloat(static_cast<Joystick*>(V(c))->axisX()); });
    BindMethod("Joystick", "AxisY", Type::Float, {}, [](Call& c) { c.ReturnFloat(static_cast<Joystick*>(V(c))->axisY()); });
    BindMethod("Joystick", "Held",  Type::Bool,  {}, [](Call& c) { c.ReturnBool(static_cast<Joystick*>(V(c))->isHeld()); });
    BindMethod("Joystick", "get_Held", Type::Bool, {}, [](Call& c) { c.ReturnBool(static_cast<Joystick*>(V(c))->isHeld()); });

    // ── Button ──
    BindMethod("Button", "GetLabel", Type::String, {}, [](Call& c) { c.ReturnString(static_cast<Button*>(V(c))->label); });
    BindMethod("Button", "SetLabel", Type::Void, {{Type::String, "text"}}, [](Call& c) { static_cast<Button*>(V(c))->setLabel(c.GetString(0)); });
    BindMethod("Button", "get_Label", Type::String, {}, [](Call& c) { c.ReturnString(static_cast<Button*>(V(c))->label); });
    BindMethod("Button", "set_Label", Type::Void, {{Type::String, "text"}}, [](Call& c) { static_cast<Button*>(V(c))->setLabel(c.GetString(0)); });
    BindMethod("Button", "set_On", Type::Void, {{Type::Bool, "value"}}, [](Call& c) { static_cast<Button*>(V(c))->stateOn = c.GetBool(0); });   // sprintBtn.On = true  (toggle state; get_On is on every view)
    // button.SetStyle("glass" | "accent"): the game's two button looks (the same as the XML  style="..."  attribute)
    BindMethod("Button", "SetStyle", Type::Void, {{Type::String, "style"}}, [](Call& c) {
        const std::string st = c.GetString(0);
        if (XmlUI::isStyleFile(st)) { SceneUi::setStyle(V(c), st); return; }       // a style file needs the GL thread (its vector texture): queued
        if (!XmlUI::applyButtonStyle(*static_cast<Button*>(V(c)), c.GetString(0))) LOGW("Button.SetStyle(\"%s\"): unknown style (glass | accent)", c.GetString(0).c_str());
    });
    // ── TextView ──
    BindMethod("TextView", "GetText", Type::String, {}, [](Call& c) { c.ReturnString(static_cast<TextView*>(V(c))->getText()); });
    BindMethod("TextView", "SetText", Type::Void, {{Type::String, "text"}}, [](Call& c) { static_cast<TextView*>(V(c))->setText(c.GetString(0)); });
    BindMethod("TextView", "get_Text", Type::String, {}, [](Call& c) { c.ReturnString(static_cast<TextView*>(V(c))->getText()); });
    BindMethod("TextView", "set_Text", Type::Void, {{Type::String, "text"}}, [](Call& c) { static_cast<TextView*>(V(c))->setText(c.GetString(0)); });
    // ── EditText ──
    BindMethod("EditText", "GetText", Type::String, {}, [](Call& c) { c.ReturnString(static_cast<EditText*>(V(c))->getText()); });
    BindMethod("EditText", "SetText", Type::Void, {{Type::String, "text"}}, [](Call& c) { static_cast<EditText*>(V(c))->setText(c.GetString(0)); });
    BindMethod("EditText", "get_Text", Type::String, {}, [](Call& c) { c.ReturnString(static_cast<EditText*>(V(c))->getText()); });
    BindMethod("EditText", "set_Text", Type::Void, {{Type::String, "text"}}, [](Call& c) { static_cast<EditText*>(V(c))->setText(c.GetString(0)); });
    bindChanged("EditText");
    // ── Switch (SetOn / On = refresh from state: does NOT count as a user change) ──
    BindMethod("Switch", "IsOn",  Type::Bool, {}, [](Call& c) { c.ReturnBool(static_cast<Switch*>(V(c))->on); });
    BindMethod("Switch", "SetOn", Type::Void, {{Type::Bool, "on"}}, [](Call& c) { static_cast<Switch*>(V(c))->setValueSilent(c.GetBool(0)); });
    BindMethod("Switch", "get_On", Type::Bool, {}, [](Call& c) { c.ReturnBool(static_cast<Switch*>(V(c))->on); });
    BindMethod("Switch", "set_On", Type::Void, {{Type::Bool, "on"}}, [](Call& c) { static_cast<Switch*>(V(c))->setValueSilent(c.GetBool(0)); });
    bindChanged("Switch");
    // ── Checkbox ──
    BindMethod("Checkbox", "IsChecked",  Type::Bool, {}, [](Call& c) { c.ReturnBool(static_cast<Checkbox*>(V(c))->checked); });
    BindMethod("Checkbox", "SetChecked", Type::Void, {{Type::Bool, "checked"}}, [](Call& c) { Checkbox* k = static_cast<Checkbox*>(V(c)); k->checked = c.GetBool(0); MARK_DIRTY; });
    BindMethod("Checkbox", "get_Checked", Type::Bool, {}, [](Call& c) { c.ReturnBool(static_cast<Checkbox*>(V(c))->checked); });
    BindMethod("Checkbox", "set_Checked", Type::Void, {{Type::Bool, "checked"}}, [](Call& c) { Checkbox* k = static_cast<Checkbox*>(V(c)); k->checked = c.GetBool(0); MARK_DIRTY; });
    bindChanged("Checkbox");
    // ── Slider ──
    BindMethod("Slider", "GetValue", Type::Float, {}, [](Call& c) { c.ReturnFloat(static_cast<Slider*>(V(c))->value); });
    BindMethod("Slider", "SetValue", Type::Void, {{Type::Float, "v"}}, [](Call& c) { static_cast<Slider*>(V(c))->setValueSilent(c.GetFloat(0)); });
    BindMethod("Slider", "get_Value", Type::Float, {}, [](Call& c) { c.ReturnFloat(static_cast<Slider*>(V(c))->value); });
    BindMethod("Slider", "set_Value", Type::Void, {{Type::Float, "v"}}, [](Call& c) { static_cast<Slider*>(V(c))->setValueSilent(c.GetFloat(0)); });
    bindChanged("Slider");
    // ── ProgressBar ──
    BindMethod("ProgressBar", "GetProgress", Type::Float, {}, [](Call& c) { c.ReturnFloat(static_cast<ProgressBar*>(V(c))->getProgress()); });
    BindMethod("ProgressBar", "SetProgress", Type::Void, {{Type::Float, "p"}}, [](Call& c) { static_cast<ProgressBar*>(V(c))->setProgress(c.GetFloat(0)); MARK_DIRTY; });
    // SetProgressAnimated(p, seconds): the fill slides to p over `seconds`
    BindMethod("ProgressBar", "SetProgressAnimated", Type::Void, {{Type::Float, "p"}, {Type::Float, "seconds"}},
        [](Call& c) { static_cast<ProgressBar*>(V(c))->setProgress(c.GetFloat(0), c.GetFloat(1)); MARK_DIRTY; });
    // image.ShowShadowMap(): shows the sun's shadow map (the debug panel's preview). The map is created by the first shadow pass, so
    // call it every frame while the preview is on: it does nothing until the map exists, and the image does not own the texture.
    BindMethod("ImageView", "ShowShadowMap", Type::Void, {}, [](Call& c) {
        const GLuint t = API_getShadowMapTexture();
        ImageView* iv = static_cast<ImageView*>(V(c));
        if (t != 0 && iv->texture != t) { iv->forgetTexture(); iv->setTexture(t); }
    });
    // image.SetImage("ui/x.png"): swaps the picture (loaded on the GL thread by the next frame). Call it only when the path changes.
    BindMethod("ImageView", "SetImage", Type::Void, {{Type::String, "path"}},
        [](Call& c) { SceneUi::setImage(static_cast<ImageView*>(V(c)), c.GetString(0)); });
    BindMethod("ImageView", "SetTint", Type::Void, {{Type::Float, "r"}, {Type::Float, "g"}, {Type::Float, "b"}, {Type::Float, "a"}},
        [](Call& c) { static_cast<ImageView*>(V(c))->setTint(Color(c.GetFloat(0), c.GetFloat(1), c.GetFloat(2), c.GetFloat(3))); });
    BindMethod("ProgressBar", "get_Progress", Type::Float, {}, [](Call& c) { c.ReturnFloat(static_cast<ProgressBar*>(V(c))->getProgress()); });
    BindMethod("ProgressBar", "set_Progress", Type::Void, {{Type::Float, "p"}}, [](Call& c) { static_cast<ProgressBar*>(V(c))->setProgress(c.GetFloat(0)); MARK_DIRTY; });
}

} // namespace ScriptBindings
