#pragma once
#include "View.h"
#include "../core/Batch.h"
#include "../core/Touch.h"
#include "../core/DirtyFlag.h"
#include "io/FileSystem.h"
#include <functional>
#include <cmath>
#include <vector>
#include <algorithm>
#include <GLES2/gl2.h>

// stbi — implementation lives in engine/TextureCache.cpp, same as ImageView
extern "C" unsigned char* stbi_load_from_memory(
    const unsigned char*, int, int*, int*, int*, int);
extern "C" void stbi_image_free(void*);

// gAssetMgr — declared in app/AndroidEntry.cpp, same as everywhere else
#include <android/asset_manager.h>
extern AAssetManager* gAssetMgr;

// ─────────────────────────────────────────────────────────────────────────────
// Joystick — virtual thumbstick with separate images for outer ring and inner
//            knob, overlay views, and radial-clamp knob movement.
//
// ── Procedural (no images) ───────────────────────────────────────────────────
//   joy.setPos(x, y).setSize(d, d);
//   joy.outerR = AU(144);  joy.knobR = AU(52);
//   joy.onMove = [](float nx, float ny){ ... };
//
// ── Image backgrounds ────────────────────────────────────────────────────────
//   // Option A — pass a pre-uploaded GL texture handle:
//   joy.setOuterTexture(outerTex);
//   joy.setKnobTexture(knobTex);
//
//   // Option B — load straight from the APK asset folder (most convenient):
//   joy.setOuterImage("ui/joy_base.png");
//   joy.setKnobImage("ui/joy_knob.png");
//
//   // Tint / color-multiply on top of the image:
//   joy.setOuterTint(Color::WHITE);   // default — no tint
//   joy.setKnobTint(Color(1,1,1,0.8f));
//
// ── Overlay views ────────────────────────────────────────────────────────────
//   // Drawn after the knob.  x/y = pixel offset from joystick center.
//   joy.addOverlay(&myIcon);
// ─────────────────────────────────────────────────────────────────────────────
extern float gScreenW;

class Joystick : public View {
public:
    VIEW_COVARIANT(Joystick)

    // ── Radii ──────────────────────────────────────────────────────────────
    float outerR = AU(144);
    float knobR  = AU(52);

    // ── Procedural colors (used when no image is set) ──────────────────────
    Color outerColor       = Color(1.f, 1.f, 1.f, 0.07f);
    Color outerBorderColor = Color(1.f, 1.f, 1.f, 0.22f);
    Color knobColorIdle    = Color(0.45f, 0.65f, 1.0f, 0.55f);
    Color knobColorActive  = Color(0.25f, 0.55f, 1.0f, 0.90f);

    // ── Outer ring image ───────────────────────────────────────────────────

    // Set from a pre-uploaded GL texture handle.
    Joystick& setOuterTexture(GLuint tex) {
        _freeOuter();
        _outerTex     = tex;
        _outerOwns    = false;
        MARK_DIRTY;
        return *this;
    }
    // Load directly from APK assets — e.g. "ui/joy_base.png"
    Joystick& setOuterImage(const char* assetPath) {
        GLuint tex = _loadAsset(assetPath);
        if (tex) {
            _freeOuter();
            _outerTex  = tex;
            _outerOwns = true;
        }
        MARK_DIRTY;
        return *this;
    }
    // Color multiplied onto the outer image (default WHITE = no tint).
    Joystick& setOuterTint(Color c) { _outerTint = c; MARK_DIRTY; return *this; }

    // ── Inner knob image ───────────────────────────────────────────────────

    // Set from a pre-uploaded GL texture handle.
    Joystick& setKnobTexture(GLuint tex) {
        _freeKnob();
        _knobTex   = tex;
        _knobOwns  = false;
        MARK_DIRTY;
        return *this;
    }
    // Load directly from APK assets — e.g. "ui/joy_knob.png"
    Joystick& setKnobImage(const char* assetPath) {
        GLuint tex = _loadAsset(assetPath);
        if (tex) {
            _freeKnob();
            _knobTex  = tex;
            _knobOwns = true;
        }
        MARK_DIRTY;
        return *this;
    }
    // Color multiplied onto the knob image (default WHITE = no tint).
    Joystick& setKnobTint(Color c) { _knobTint = c; MARK_DIRTY; return *this; }

    // ── Clear images (revert to procedural rendering) ──────────────────────
    Joystick& clearOuterImage() { _freeOuter(); MARK_DIRTY; return *this; }
    Joystick& clearKnobImage()  { _freeKnob();  MARK_DIRTY; return *this; }

    // ── Overlay views ──────────────────────────────────────────────────────
    // x/y of each overlay = pixel offset from the joystick center.
    Joystick& addOverlay(View* v) {
        if (v && std::find(_overlays.begin(), _overlays.end(), v) == _overlays.end())
            _overlays.push_back(v);
        return *this;
    }
    Joystick& removeOverlay(View* v) {
        _overlays.erase(std::remove(_overlays.begin(), _overlays.end(), v),
                        _overlays.end());
        return *this;
    }
    Joystick& clearOverlays() { _overlays.clear(); return *this; }

    // ── Dynamic mode ───────────────────────────────────────────────────────
    // false (default): a static stick - only a touch inside it works. true: a touch anywhere on the half of the screen the stick rests in
    // moves the stick's centre to the touch point, and the knob follows the finger from there (the stick returns home on release).
    // Put a dynamic stick FIRST in the layout: later views are hit-tested first, so the buttons on top of its half keep their touches.
    bool dynamic = false;
    bool hitTest(float tx, float ty) const override {
        if (!dynamic) return contains(tx, ty);
        const bool leftHalf = (x + w * 0.5f) < gScreenW * 0.5f;
        return leftHalf ? (tx <= gScreenW * 0.5f) : (tx > gScreenW * 0.5f);
    }

    // ── Movement callback ──────────────────────────────────────────────────
    std::function<void(float nx, float ny)> onMove;

    // ── Read normalised output without a callback ──────────────────────────
    float axisX()  const { return _active ? _knobDX / outerR : 0.f; }
    float axisY()  const { return _active ? _knobDY / outerR : 0.f; }
    bool  isHeld() const { return _active; }

    // ── Constructor / destructor ───────────────────────────────────────────
    Joystick() {
        w = h = outerR * 2.0f;
        wantsMove = true;
    }
    ~Joystick() override { _freeOuter(); _freeKnob(); }

    // ── Per-frame update ──────────────────────────────────────────────────
    void update(float /*dt*/) override {
        if (!_active || !onMove) return;
        onMove(_knobDX / outerR, _knobDY / outerR);
    }

    // ── Draw ──────────────────────────────────────────────────────────────
    void draw() override {
        if (!visible || w <= 0 || h <= 0) return;

        if (!(dynamic && _active)) {                  // a dynamic stick in use stays where the finger went down
            _cx = x + w * 0.5f;
            _cy = y + h * 0.5f;
        }

        // ── Outer ring / base ─────────────────────────────────────────────
        float od = outerR * 2.0f;
        float ox = _cx - outerR;
        float oy = _cy - outerR;

        if (_outerTex) {
            Color t = _outerTint.withAlpha(_outerTint.a * alpha);
            gBatch.quad(ox, oy, od, od,
                        0.f, 0.f, 1.f, 1.f,
                        t, t, t, t,
                        MODE_IMAGE, 0, _outerTex, baseLayer());
        } else {
            Color oc = outerColor.withAlpha(outerColor.a * alpha);
            gBatch.quad(ox, oy, od, od, oc, MODE_ROUND, outerR, 0, baseLayer());
            // Outline ring (true stroke) instead of a second filled disc inside the first.
            float  bw = AU(3.f);
            Color  bc = outerBorderColor.withAlpha(outerBorderColor.a * alpha);
            gBatch.strokeQuad(ox, oy, od, od, bw, bc, outerR, baseLayer());
        }

        // ── Inner knob ────────────────────────────────────────────────────
        float kd = knobR * 2.0f;
        float kx = _cx + _knobDX - knobR;
        float ky = _cy + _knobDY - knobR;

        if (_knobTex) {
            Color t = _knobTint.withAlpha(_knobTint.a * alpha);
            gBatch.quad(kx, ky, kd, kd,
                        0.f, 0.f, 1.f, 1.f,
                        t, t, t, t,
                        MODE_IMAGE, 0, _knobTex, baseLayer());
        } else {
            Color& base = _active ? knobColorActive : knobColorIdle;
            Color  kc   = base.withAlpha(base.a * alpha);
            gBatch.shadowQuad(kx, ky, kd, kd, 0.f, AU(4.f), AU(10.f),
                              Color(0.f, 0.f, 0.f, 0.30f * alpha), knobR, baseLayer());
            gBatch.quad(kx, ky, kd, kd, kc, MODE_ROUND, knobR, 0, baseLayer());
            gBatch.strokeQuad(kx, ky, kd, kd, AU(2.f), Color(1.f, 1.f, 1.f, 0.35f * alpha), knobR, baseLayer());
        }

        // ── Overlay views ─────────────────────────────────────────────────
        for (View* v : _overlays) {
            if (!v || !v->visible) continue;
            v->uiLayerBase = uiLayerBase;
            float sx = v->x, sy = v->y;
            v->x = _cx + sx - v->w * 0.5f;
            v->y = _cy + sy - v->h * 0.5f;
            v->draw();
            v->x = sx; v->y = sy;
        }
    }

    // ── Touch ─────────────────────────────────────────────────────────────
    bool onTouch(float tx, float ty) override {
        if (!visible || !hitTest(tx, ty)) return false;
        _active = true;
        if (dynamic) { _cx = tx; _cy = ty; }          // the stick jumps to the touch: the knob starts at its centre
        else         { _cx = x + w * 0.5f; _cy = y + h * 0.5f; }
        _clampKnob(tx, ty);
        TOUCH._lastConsumer = this;
        MARK_DIRTY;
        return true;
    }
    void onTouchMove(float tx, float ty) override {
        if (!_active) return;
        _clampKnob(tx, ty);
        if (onMove) onMove(_knobDX / outerR, _knobDY / outerR);
        MARK_DIRTY;
    }
    void onTouchUp(float tx, float ty) override {
        _active = false;
        _knobDX = 0; _knobDY = 0;
        if (onMove) onMove(0.f, 0.f);
        MARK_DIRTY;
    }

private:
    float _cx = 0, _cy = 0;
    float _knobDX = 0, _knobDY = 0;
    bool  _active = false;

    GLuint _outerTex  = 0;  bool _outerOwns = false;  Color _outerTint = Color::WHITE;
    GLuint _knobTex   = 0;  bool _knobOwns  = false;  Color _knobTint  = Color::WHITE;

    std::vector<View*> _overlays;

    void _freeOuter() { if (_outerOwns && _outerTex) { glDeleteTextures(1, &_outerTex); } _outerTex = 0; _outerOwns = false; }
    void _freeKnob()  { if (_knobOwns  && _knobTex)  { glDeleteTextures(1, &_knobTex);  } _knobTex  = 0; _knobOwns  = false; }

    // Load a PNG/JPEG from the APK asset folder and upload to a GL texture.
    // Returns 0 on failure (missing asset, decode error, no GL context).
    static GLuint _loadAsset(const char* path) {
        if (!gAssetMgr || !path) return 0;

        AAsset* asset = FileSystem::openAsset(path);
        if (!asset) return 0;

        size_t         sz  = AAsset_getLength(asset);
        unsigned char* buf = new unsigned char[sz];
        AAsset_read(asset, buf, sz);
        AAsset_close(asset);

        int w = 0, h = 0, ch = 0;
        unsigned char* px = stbi_load_from_memory(buf, (int)sz, &w, &h, &ch, 4);
        delete[] buf;
        if (!px) return 0;

        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, px);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        stbi_image_free(px);
        return tex;
    }

    void _clampKnob(float tx, float ty) {
        float dx  = tx - _cx, dy = ty - _cy;
        float len = sqrtf(dx*dx + dy*dy);
        if (len > outerR) { float inv = outerR/len; dx *= inv; dy *= inv; }
        _knobDX = dx; _knobDY = dy;
    }
};
