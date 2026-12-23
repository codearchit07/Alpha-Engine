#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// EditText — Android-style single-line text input.
//
// Usage:
//   static EditText et;
//   et.setPos(x, y).setWidth(AU(480)).setHeight(AU(96))
//     .setHint("Enter name…")
//     .setHintColor(Color::hex(0x888888))
//     .setTextColor(Color::WHITE)
//     .setBackgroundColor(Color::hex(0x1A1A2E))
//     .setCornerRadius(AU(20))
//     .setBorder(Color::hex(0x3D5AFE), AU(3.f))
//     .setOnTextChanged([](const std::string& s){ LOGI("text: %s", s.c_str()); })
//     .setOnSubmit([](const std::string& s){ /* enter pressed */ });
//   screen.add(&et);
//
// To type into it programmatically (e.g. from an on-screen keyboard bridge):
//   et.appendChar('A');
//   et.deleteChar();        // backspace
//   et.setText("hello");
//
// Focused state:
//   et.focus();             // request focus
//   et.blur();              // release focus
//   et.isFocused()          // query
//
// The cursor blinks automatically — call update(dt) every frame (the Screen
// does this automatically if the EditText is part of a screen).
// ─────────────────────────────────────────────────────────────────────────────
#include "View.h"
#include "../core/DirtyFlag.h"
#include "../core/Batch.h"
#include "core/FontRenderer.h"
#include <string>
#include <functional>

void showAndroidKeyboard();
void hideAndroidKeyboard();
void syncAndroidKeyboardText(const std::string& text);

class EditText : public View {
public:
    VIEW_COVARIANT(EditText)

    // ── Construction defaults ──────────────────────────────────────────────
    EditText() {
        w            = MATCH_PARENT;
        h            = AU(96);
        cornerRadius = AU(20);
        bgColor      = Color::hex(0x1A1A2E);
        border.color = Color::hex(0x3D5AFE, 0.55f);
        border.width = AU(3.f);
        padding      = EdgeInsets(0, AU(28), 0, AU(28));  // left/right text padding
    }
    
    inline static EditText* gActiveEditText = nullptr;

    // ── Content ────────────────────────────────────────────────────────────
    EditText& setText(const std::string& t) {
        _text = t;
        _cursor = (int)_text.size();
        if (_onTextChanged) _onTextChanged(_text);
        MARK_DIRTY;
        return *this;
    }
    const std::string& getText()  const { return _text; }
    bool               isEmpty()  const { return _text.empty(); }

    // ── Hint ───────────────────────────────────────────────────────────────
    EditText& setHint(const std::string& h) { _hint = h;     MARK_DIRTY; return *this; }
    EditText& setHintColor(Color c)         { _hintColor = c; MARK_DIRTY; return *this; }
    const std::string& getHint() const      { return _hint; }

    // ── Text appearance ────────────────────────────────────────────────────
    EditText& setTextColor(Color c)  { _textColor = c;  MARK_DIRTY; return *this; }
    EditText& setFont(Font* f)       { _font = f;       MARK_DIRTY; return *this; }
    // Password mode: displays bullets instead of actual text
    EditText& setPasswordMode(bool p){ _password = p;   MARK_DIRTY; return *this; }
    // Max characters (0 = unlimited)
    EditText& setMaxLength(int m)    { _maxLen = m;     return *this; }

    // ── Highlight / focus border ───────────────────────────────────────────
    EditText& setFocusBorderColor(Color c) { _focusBorderColor = c; return *this; }

    // ── Callbacks ──────────────────────────────────────────────────────────
    EditText& setOnTextChanged(std::function<void(const std::string&)> cb) {
        _onTextChanged = cb; return *this;
    }
    EditText& setOnSubmit(std::function<void(const std::string&)> cb) {
        _onSubmit = cb; return *this;
    }
    EditText& setOnFocusChanged(std::function<void(bool focused)> cb) {
        _onFocusChanged = cb; return *this;
    }

    // ── Programmatic keyboard input ────────────────────────────────────────
    // Call these from your on-screen keyboard or JNI IME bridge.
    void appendChar(char c) {
        if (_maxLen > 0 && (int)_text.size() >= _maxLen) return;
        _text.insert(_text.begin() + _cursor, c);
        _cursor++;
        changedCount++; if (_onTextChanged) _onTextChanged(_text);
        MARK_DIRTY;
    }
    void appendString(const std::string& s) {
        for (char c : s) appendChar(c);
    }
    void deleteChar() {           // backspace
        if (_cursor <= 0 || _text.empty()) return;
        _text.erase(_text.begin() + _cursor - 1);
        _cursor--;
        changedCount++; if (_onTextChanged) _onTextChanged(_text);
        MARK_DIRTY;
    }
    void deleteForward() {        // delete key
        if (_cursor >= (int)_text.size()) return;
        _text.erase(_text.begin() + _cursor);
        changedCount++; if (_onTextChanged) _onTextChanged(_text);
        MARK_DIRTY;
    }
    void submit() {
        if (_onSubmit) _onSubmit(_text);
    }
    void clearText() {
        _text.clear(); _cursor = 0;
        changedCount++; if (_onTextChanged) _onTextChanged(_text);
        MARK_DIRTY;
    }

    // ── Cursor movement ────────────────────────────────────────────────────
    void moveCursorLeft()  { if (_cursor > 0)              { _cursor--; MARK_DIRTY; } }
    void moveCursorRight() { if (_cursor < (int)_text.size()) { _cursor++; MARK_DIRTY; } }
    void moveCursorHome()  { _cursor = 0;                  MARK_DIRTY; }
    void moveCursorEnd()   { _cursor = (int)_text.size();  MARK_DIRTY; }

    // ── Focus ──────────────────────────────────────────────────────────────
    void focus() {
    if (gActiveEditText && gActiveEditText != this)
        gActiveEditText->blur();
    gActiveEditText = this;
    // IMPORTANT:
    // Even if already focused, force keyboard refresh
    syncAndroidKeyboardText(_text);
    showAndroidKeyboard();
    if (!_focused) {
        _focused = true;
        _cursorTimer = 0.f;
        _cursorOn    = true;
        if (_onFocusChanged)
            _onFocusChanged(true);
    }
    MARK_DIRTY;
    }
    void blur() {
        if (!_focused) return;
        if (gActiveEditText == this) gActiveEditText = nullptr;
        _focused  = false;
        hideAndroidKeyboard();
        _cursorOn = false;
        if (_onFocusChanged) _onFocusChanged(false);
        MARK_DIRTY;
    }
    bool isFocused() const { return _focused; }

    // ── Per-frame update: blink cursor ─────────────────────────────────────
    void update(float dt) override {
        if (!_focused) return;
        _cursorTimer += dt;
        if (_cursorTimer >= _cursorBlinkHz) {
            _cursorTimer -= _cursorBlinkHz;
            _cursorOn = !_cursorOn;
            MARK_DIRTY;
        }
    }

    // ── Draw ──────────────────────────────────────────────────────────────
    void draw() override {
        if (!visible || w < 0 || h < 0) return;

        drawShadow();

        // Background + border — swap border color when focused
        Color savedBorderColor = border.color;
        if (_focused) border.color = _focusBorderColor;
        drawBorder();
        drawBackground();
        border.color = savedBorderColor;

        // Text / hint rendering
        Font* fnt   = _font ? _font : FONTS.body();
        if (!fnt) return;
        float capH  = fnt->capHeight();
        float textX = x + padding.left;
        // Vertically center using cap height — same method as TextView.cpp
        float textY = y + (h - capH) * 0.5f + capH;
        float maxW  = w - padding.left - padding.right;

        if (_text.empty() && !_hint.empty()) {
            // Draw hint text
            Color hc = _hintColor.withAlpha(_hintColor.a * alpha);
            fnt->drawText(_hint.c_str(), textX, textY, hc, baseLayer() + 1);
        } else {
            // Build display string (password bullets or actual text)
            std::string display = _password
                ? std::string(_text.size(), '*')
                : _text;

            // Scroll text horizontally so the cursor stays visible
            float fullW = fnt->measureWidth(display.c_str());
            float scroll = 0.f;
            if (fullW > maxW) {
                std::string beforeCursor = display.substr(0, _cursor);
                float curX = fnt->measureWidth(beforeCursor.c_str());
                if (curX - _scrollOffset > maxW - AU(16))
                    _scrollOffset = curX - maxW + AU(16);
                if (curX - _scrollOffset < 0)
                    _scrollOffset = curX;
                scroll = _scrollOffset;
            } else {
                _scrollOffset = 0.f;
            }

            Color tc = _textColor.withAlpha(_textColor.a * alpha);
            fnt->drawText(display.c_str(), textX - scroll, textY, tc, baseLayer() + 1);

            // Blinking cursor bar
            if (_focused && _cursorOn) {
                std::string before = display.substr(0, _cursor);
                float cursorX = textX + fnt->measureWidth(before.c_str()) - scroll;
                float cursorH = capH * 1.3f;
                float cursorY = y + (h - cursorH) * 0.5f;

                Color cc = _textColor.withAlpha(0.9f * alpha);
                gBatch.quad(cursorX, cursorY, AU(3.f), cursorH,
                            cc, MODE_SOLID, 0, 0, baseLayer() + 2);
            }
        }
    }

    // ── Touch: tap to focus ────────────────────────────────────────────────
    bool onTouch(float tx, float ty) override {
        if (!visible || !contains(tx, ty)) return false;
        focus();
        moveCursorEnd();  // tap → move cursor to end (simple behaviour)
        TOUCH._lastConsumer = this;
        if (onTouchDown) onTouchDown(tx, ty);
        return true;
    }

    void onTouchUp(float tx, float ty) override {
        if (onTouchUp_cb) onTouchUp_cb(tx, ty);
    }

private:
    std::string _text;
    std::string _hint      = "Enter text…";
    Color       _hintColor = Color(0.5f, 0.5f, 0.5f, 1.f);
    Color       _textColor = Color::WHITE;
    Color       _focusBorderColor = Color::hex(0x82B1FF);  // bright blue when focused
    Font*       _font      = nullptr;

    bool  _password = false;
    int   _maxLen   = 0;
    int   _cursor   = 0;
    float _scrollOffset = 0.f;

    bool  _focused     = false;
    float _cursorTimer = 0.f;
    float _cursorBlinkHz = 0.53f;  // seconds per blink half-cycle
    bool  _cursorOn    = false;

    std::function<void(const std::string&)> _onTextChanged;
    std::function<void(const std::string&)> _onSubmit;
    std::function<void(bool)>               _onFocusChanged;
};
