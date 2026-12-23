#pragma once
#include "../core/Color.h"
#include "../core/Anim.h"
#include "../core/DirtyFlag.h"
#include "../core/Dp.h"
#include <string>
#include <queue>
#include <functional>

// ── Toast ─────────────────────────────────────────────────────────────────────
// Default style: slate-dark pill centred near the top of the screen (Image 2).
//
// Basic:
//   TOAST.show("Saved!");
//
// Custom:
//   TOAST.show("Gravity: ON",
//       /*duration*/2.f, Color::hex(0x2D3748), Color::WHITE,
//       Toast::Gravity::Top, /*offsetY*/AU(120), /*opacity*/1.f);
//
// Set global defaults once:
//   TOAST.defaultGravity  = Toast::Gravity::Bottom;
//   TOAST.defaultDuration = 3.f;
// ─────────────────────────────────────────────────────────────────────────────

class Toast {
public:
    enum class Gravity { Top, Center, Bottom };

    // ── Singleton ─────────────────────────────────────────────────────────────
    static Toast& get() { static Toast inst; return inst; }

    // ── Global defaults (set once, apply to every subsequent show()) ──────────
    Gravity defaultGravity  = Gravity::Top;
    float   defaultDuration = 2.0f;
    Color   defaultBg       = Color::hex(0x0F172A, 0.94f);  // deep navy glass
    Color   defaultText     = Color::hex(0xF1F5F9);
    float   defaultOpacity  = 1.0f;
    float   defaultOffsetY  = AU(70);   // distance from top anchor

    // ── API ───────────────────────────────────────────────────────────────────
    void show(const std::string& msg,
              float   duration = -1.f,           // -1 = use defaultDuration
              Color   bg       = Color(0,0,0,-1.f),   // a<0 = use defaultBg
              Color   textCol  = Color(0,0,0,-1.f),   // a<0 = use defaultText
              Gravity gravity  = Gravity::Top,
              float   offsetY  = -1.f,           // -1 = use defaultOffsetY
              float   opacity  = -1.f);          // -1 = use defaultOpacity

    // Must be called every frame from the render loop.
    void update(float dt);
    void draw();

    float screenW = 0, screenH = 0;

private:
    struct Item {
        std::string msg;
        float       duration;
        Color       bg;
        Color       textCol;
        Gravity     gravity;
        float       offsetY;
        float       opacity;
    };

    std::queue<Item> pending;

    // Active state
    std::string activeMsg;
    Color       activeBg;
    Color       activeText;
    float       activeLife  = 0;
    Gravity     activeGravity = Gravity::Top;
    float       activeOffsetY = 0;
    float       activeOpacity = 1.f;

    // Animation drivers
    float slideT   = 0;   // 0=hidden 1=shown
    float opacity  = 0;
    bool  showing    = false;
    bool  slidingOut = false;

    void startNext();
};

#define TOAST Toast::get()
