// Runtime/InputBindings.cpp  --  Input.* for G#.  Keys use Android key codes; Input.KeyCode("W") resolves a name.
//
//   Keys      Input.KeyCode(name) -> int         Input.IsKeyDown(k) / WasKeyPressed(k) / WasKeyReleased(k) -> bool
//             Input.IsAnyKeyDown() -> bool       Input.LastKey() -> int      Input.MetaState() -> int
//             Input.ConsumeKey(k, on)            true = the engine swallows that key (e.g. Back) instead of the system acting on it
//   Touches   Input.TouchCount() / ActiveTouchCount() -> int       (TouchCount includes fingers that lifted during this tick)
//             Input.TouchId(i) TouchX(i) TouchY(i) TouchDeltaX(i) TouchDeltaY(i) TouchStartX(i) TouchStartY(i) TouchPressure(i)
//             Input.TouchPhase(i) -> int (Input.PhaseCode("Began"|"Moved"|"Stationary"|"Ended"|"Cancelled"))   Input.TouchTapCount(i)
//   Gestures  while (Input.NextGesture()) { type = Input.GestureType(); ... }  -- one queue, cleared every tick
//             Input.GestureCode("Tap"|"DoubleTap"|"LongPress"|"Swipe"|"Pan"|"PinchBegin"|"Pinch"|"PinchEnd") -> int
//             GestureX GestureY GestureDX GestureDY GestureScale GestureDScale GestureSpeed GestureDir GestureCount GestureTouches
//             Swipe dir: 0 right, 1 left, 2 up, 3 down
#include "Runtime/InputBindings.h"
#include "Runtime/ScriptAPI.h"
#include "input/Input.h"
#include <string.h>
#include <strings.h>

using ScriptAPI::Call;
using ScriptAPI::Type;

namespace {
AlphaInput::Gesture gCur;   // the gesture NextGesture() last returned (read by the Gesture* getters)

AlphaInput::System& IN() { return AlphaInput::System::get(); }
const AlphaInput::Touch* T(Call& c) { return IN().touch(c.GetInt(0)); }
}

namespace InputBindings {

void registerAll() {
    using ScriptAPI::BindStatic;
    // ---- keys ----
    BindStatic("Input", "KeyCode",        Type::Int,  {{Type::String, "name"}}, [](Call& c) { c.ReturnInt(AlphaInput::System::keyCodeFromName(c.GetString(0).c_str())); });
    BindStatic("Input", "IsKeyDown",      Type::Bool, {{Type::Int, "key"}},     [](Call& c) { c.ReturnBool(IN().keyDown(c.GetInt(0))); });
    BindStatic("Input", "WasKeyPressed",  Type::Bool, {{Type::Int, "key"}},     [](Call& c) { c.ReturnBool(IN().keyPressed(c.GetInt(0))); });
    BindStatic("Input", "WasKeyReleased", Type::Bool, {{Type::Int, "key"}},     [](Call& c) { c.ReturnBool(IN().keyReleased(c.GetInt(0))); });
    BindStatic("Input", "IsAnyKeyDown",   Type::Bool, {}, [](Call& c) { c.ReturnBool(IN().anyKeyDown()); });
    BindStatic("Input", "LastKey",        Type::Int,  {}, [](Call& c) { c.ReturnInt(IN().lastKey()); });
    BindStatic("Input", "MetaState",      Type::Int,  {}, [](Call& c) { c.ReturnInt(IN().metaState()); });
    BindStatic("Input", "ConsumeKey",     Type::Void, {{Type::Int, "key"}, {Type::Bool, "on"}}, [](Call& c) { IN().setKeyConsumed(c.GetInt(0), c.GetBool(1)); });

    // ---- touches ----
    BindStatic("Input", "TouchCount",       Type::Int,   {}, [](Call& c) { c.ReturnInt(IN().touchCount()); });
    BindStatic("Input", "ActiveTouchCount", Type::Int,   {}, [](Call& c) { c.ReturnInt(IN().activeTouchCount()); });
    BindStatic("Input", "TouchId",       Type::Int,   {{Type::Int, "i"}}, [](Call& c) { auto* t = T(c); c.ReturnInt(t ? t->id : -1); });
    BindStatic("Input", "TouchX",        Type::Float, {{Type::Int, "i"}}, [](Call& c) { auto* t = T(c); c.ReturnFloat(t ? t->x : 0.f); });
    BindStatic("Input", "TouchY",        Type::Float, {{Type::Int, "i"}}, [](Call& c) { auto* t = T(c); c.ReturnFloat(t ? t->y : 0.f); });
    BindStatic("Input", "TouchDeltaX",   Type::Float, {{Type::Int, "i"}}, [](Call& c) { auto* t = T(c); c.ReturnFloat(t ? t->dx : 0.f); });
    BindStatic("Input", "TouchDeltaY",   Type::Float, {{Type::Int, "i"}}, [](Call& c) { auto* t = T(c); c.ReturnFloat(t ? t->dy : 0.f); });
    BindStatic("Input", "TouchStartX",   Type::Float, {{Type::Int, "i"}}, [](Call& c) { auto* t = T(c); c.ReturnFloat(t ? t->startX : 0.f); });
    BindStatic("Input", "TouchStartY",   Type::Float, {{Type::Int, "i"}}, [](Call& c) { auto* t = T(c); c.ReturnFloat(t ? t->startY : 0.f); });
    BindStatic("Input", "TouchPressure", Type::Float, {{Type::Int, "i"}}, [](Call& c) { auto* t = T(c); c.ReturnFloat(t ? t->pressure : 0.f); });
    BindStatic("Input", "TouchPhase",    Type::Int,   {{Type::Int, "i"}}, [](Call& c) { auto* t = T(c); c.ReturnInt(t ? t->phase : (int)AlphaInput::TouchPhase::Ended); });
    BindStatic("Input", "TouchTapCount", Type::Int,   {{Type::Int, "i"}}, [](Call& c) { auto* t = T(c); c.ReturnInt(t ? t->tapCount : 0); });
    BindStatic("Input", "PhaseCode", Type::Int, {{Type::String, "name"}}, [](Call& c) {
        const std::string n = c.GetString(0); int v = -1;
        if (!strcasecmp(n.c_str(), "Began")) v = 0; else if (!strcasecmp(n.c_str(), "Moved")) v = 1; else if (!strcasecmp(n.c_str(), "Stationary")) v = 2;
        else if (!strcasecmp(n.c_str(), "Ended")) v = 3; else if (!strcasecmp(n.c_str(), "Cancelled")) v = 4;
        c.ReturnInt(v);
    });

    // ---- gestures ----
    BindStatic("Input", "NextGesture", Type::Bool, {}, [](Call& c) { c.ReturnBool(IN().nextGesture(gCur)); });
    BindStatic("Input", "GestureType",    Type::Int,   {}, [](Call& c) { c.ReturnInt(gCur.type); });
    BindStatic("Input", "GestureX",       Type::Float, {}, [](Call& c) { c.ReturnFloat(gCur.x); });
    BindStatic("Input", "GestureY",       Type::Float, {}, [](Call& c) { c.ReturnFloat(gCur.y); });
    BindStatic("Input", "GestureDX",      Type::Float, {}, [](Call& c) { c.ReturnFloat(gCur.dx); });
    BindStatic("Input", "GestureDY",      Type::Float, {}, [](Call& c) { c.ReturnFloat(gCur.dy); });
    BindStatic("Input", "GestureScale",   Type::Float, {}, [](Call& c) { c.ReturnFloat(gCur.scale); });
    BindStatic("Input", "GestureDScale",  Type::Float, {}, [](Call& c) { c.ReturnFloat(gCur.dscale); });
    BindStatic("Input", "GestureSpeed",   Type::Float, {}, [](Call& c) { c.ReturnFloat(gCur.speed); });
    BindStatic("Input", "GestureDir",     Type::Int,   {}, [](Call& c) { c.ReturnInt(gCur.dir); });
    BindStatic("Input", "GestureCount",   Type::Int,   {}, [](Call& c) { c.ReturnInt(gCur.count); });
    BindStatic("Input", "GestureTouches", Type::Int,   {}, [](Call& c) { c.ReturnInt(gCur.touches); });
    BindStatic("Input", "GestureCode", Type::Int, {{Type::String, "name"}}, [](Call& c) {
        static const struct { const char* n; int v; } G[] = {
            {"Tap",1},{"DoubleTap",2},{"LongPress",3},{"Swipe",4},{"Pan",5},{"PinchBegin",6},{"Pinch",7},{"PinchEnd",8} };
        const std::string n = c.GetString(0); int v = 0;
        for (auto& g : G) if (!strcasecmp(n.c_str(), g.n)) { v = g.v; break; }
        c.ReturnInt(v);
    });
}

} // namespace InputBindings
