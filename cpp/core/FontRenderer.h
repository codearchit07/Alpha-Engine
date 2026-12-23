#pragma once

#include <GLES2/gl2.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include <map>

#include "core/Color.h"
#include "compat/CompatRenderer.h"

extern int ATLAS_W;
extern int ATLAS_H;

struct GlyphInfo {
    float u0, v0, u1, v1;
    int   width, height;
    int   bearingX, bearingY;
    unsigned int advance;
};

class Font {
public:

    bool loadFromMemory(unsigned char* data, size_t size, int pixelSize);

    void reloadTexture();

    void drawText(
        const char* text,
        float x,
        float y,
        Color color = Color::WHITE,
        int layer = 0
    );

    float measureWidth(const char* text);

    // Metrics
    float ascender() const {
        return ascender_;
    }

    float descender() const {
        return descender_;
    }

    float lineHeight() {
        return ascender_ - descender_ + leading_;
    }

    float capHeight() const {
        return capHeight_;
    }

    GLuint atlasTexture = 0;
    int fontSize = 0;

    unsigned char* atlasData = nullptr;

    ~Font() {
        if (atlasData)
            delete[] atlasData;
    }

private:

    std::map<unsigned char, GlyphInfo> glyphs;

    FT_Library ft = nullptr;
    FT_Face    face = nullptr;

    float ascender_  = 0.f;
    float descender_ = 0.f;
    float leading_   = 0.f;
    float capHeight_ = 0.f;

    int curX = 0;
    int curY = 0;
    int rowH = 0;

    bool packGlyph(unsigned char c);

    void uploadAtlas();
};

extern Font gFont;