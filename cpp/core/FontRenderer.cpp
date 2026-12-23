#include "core/FontRenderer.h"
#include "core/Batch.h"
#include <android/log.h>
#include <cstring>
#include <set>
#include <cstdlib>

#define TAG  "Font"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

Font gFont;

int ATLAS_W = CompatRenderer::getMaxAtlasSize();
int ATLAS_H = ATLAS_W / 2;

bool Font::packGlyph(unsigned char c) {
    if(!face) return false;
    // FT_LOAD_TARGET_NORMAL = best quality hinting for normal rendering
    if(FT_Load_Char(face, c, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL)) return false;

    FT_Bitmap& bm = face->glyph->bitmap;
    int bw = (int)bm.width;
    int bh = (int)bm.rows;

    if(curX + bw + 2 >= ATLAS_W) { curX=0; curY+=rowH+2; rowH=0; }
    if(curY + bh + 2 >= ATLAS_H) { LOGE("Font atlas full!"); return false; }

    for(int row=0; row<bh; row++)
        memcpy(&atlasData[(curY+row)*ATLAS_W + curX],
               bm.buffer + row*bm.pitch, bw);

    GlyphInfo g;
    g.u0 = (float)curX          / ATLAS_W;
    g.v0 = (float)curY          / ATLAS_H;
    g.u1 = (float)(curX+bw)     / ATLAS_W;
    g.v1 = (float)(curY+bh)     / ATLAS_H;
    g.width    = bw;
    g.height   = bh;
    g.bearingX = face->glyph->bitmap_left;
    g.bearingY = face->glyph->bitmap_top;
    g.advance  = (unsigned int)face->glyph->advance.x;
    glyphs[c]  = g;

    curX += bw+2;
    if(bh>rowH) rowH=bh;
    return true;
}

void Font::uploadAtlas() {
    if(atlasTexture) glDeleteTextures(1, &atlasTexture);
    glGenTextures(1, &atlasTexture);
    glBindTexture(GL_TEXTURE_2D, atlasTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA,
                 ATLAS_W, ATLAS_H, 0, GL_ALPHA, GL_UNSIGNED_BYTE, atlasData);
    // GL_LINEAR gives smooth sub-pixel rendering, sharper than nearest for real font sizes
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

}

// Called after GL context loss to re-upload without re-rasterising
void Font::reloadTexture() {
    if(!atlasData) return;
    atlasTexture = 0; // force re-creation
    uploadAtlas();
}

bool Font::loadFromMemory(unsigned char* data, size_t size, int fs) {
    fontSize = fs;
    glyphs.clear();
    curX=curY=rowH=0;

    if(!atlasData) atlasData = new unsigned char[ATLAS_W * ATLAS_H];
    memset(atlasData, 0, ATLAS_W * ATLAS_H);

    if(FT_Init_FreeType(&ft))            { LOGE("FT_Init failed"); return false; }
    if(FT_New_Memory_Face(ft, data, (FT_Long)size, 0, &face))
                                          { LOGE("FT_New_Memory_Face failed"); return false; }
    FT_Set_Pixel_Sizes(face, 0, fs);

    // Collect accurate vertical metrics BEFORE rasterising glyphs
    float scale = (float)face->size->metrics.y_ppem / face->units_per_EM;
    ascender_  =  (float)(face->size->metrics.ascender  >> 6);
    descender_ = -(float)(face->size->metrics.descender >> 6); // stored as negative
    leading_   = (float)(face->size->metrics.height >> 6) - ascender_ - descender_;

    // Cap height: measure capital 'H'
    if(FT_Load_Char(face, 'H', FT_LOAD_RENDER) == 0)
        capHeight_ = (float)face->glyph->bitmap.rows;
    else
        capHeight_ = ascender_ * 0.72f;

    // Pre-pack all printable ASCII
    for(unsigned char c=32; c<128; c++) packGlyph(c);

    uploadAtlas();

    return true;
}

void Font::drawText(const char* text, float x, float y, Color color, int layer) {
    if(!atlasTexture) {
        // A font made off the GL thread (a canvas inflated on the simulation thread, a script spawning a view) has its glyph
        // bitmap but no GL texture. drawText always runs on the GL thread: upload it now instead of drawing nothing.
        reloadTexture();
        if(!atlasTexture) {
            static std::set<const Font*> warned;
            if(text && text[0] && warned.insert(this).second) LOGW("Font %d px has no atlas texture and could not get one: its text is not drawn", (int)fontSize);
            return;
        }
    }
    if(!text) return;
    float px = x;
    for(const char* p=text; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if(c<32||c>=128){ px += fontSize*0.3f; continue; }
        auto it = glyphs.find(c);
        if(it==glyphs.end()) continue;
        const GlyphInfo& g = it->second;
        if(g.width>0 && g.height>0) {
            float gx = px + g.bearingX;
            float gy = y  - g.bearingY;
            gBatch.quad(gx, gy, (float)g.width, (float)g.height,
                        g.u0, g.v0, g.u1, g.v1,
                        color, color, color, color,
                        MODE_TEXT, 0.f, atlasTexture, layer);
        }
        px += (float)(g.advance >> 6);
    }
}

float Font::measureWidth(const char* text) {
    float w=0;
    for(const char* p=text; *p; p++) {
        auto it=glyphs.find((unsigned char)*p);
        if(it!=glyphs.end()) w+=(float)(it->second.advance>>6);
    }
    return w;
}
