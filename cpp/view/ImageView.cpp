#include "ImageView.h"
#include "../core/Batch.h"
#include <algorithm>
#include <cmath>

// STB_IMAGE_IMPLEMENTATION is defined in engine/TextureCache.cpp
bool ImageView::loadFromMemory(unsigned char* data, int len) {
    int ch = 0;
    unsigned char* px = stbi_load_from_memory(data, len, &imgW, &imgH, &ch, 4);
    if(!px) return false;

    if(ownsTexture && texture) glDeleteTextures(1, &texture);
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, imgW, imgH, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    stbi_image_free(px);
    ownsTexture = true;
    MARK_DIRTY;
    return true;
}

// ── computeRects ──────────────────────────────────────────────────────────────
// Given the view bounds (x,y,w,h) and the image natural size (imgW,imgH),
// compute the draw rect (dx,dy,dw,dh) and UV rect (u0,v0,u1,v1).
//
// UV rect controls which part of the image is sampled:
//   (0,0)→(1,1) = full image
//   centre-crop might use (0.1,0)→(0.9,1) to cut the sides
//
// Draw rect controls where on screen the image renders:
//   FIT_CENTER may not fill the full view (letterboxed), so dx/dy/dw/dh ≠ x/y/w/h
// ─────────────────────────────────────────────────────────────────────────────
void ImageView::computeRects(float& dx, float& dy, float& dw, float& dh,
                               float& u0, float& v0, float& u1, float& v1) const {
    // Default: full image, full view
    dx=x; dy=y; dw=w; dh=h;
    u0=0; v0=0; u1=1; v1=1;

    if(imgW <= 0 || imgH <= 0) return;  // unknown size → stretch

    float viewAR  = w / h;
    float imgAR   = (float)imgW / (float)imgH;

    switch(scaleType) {

        // ── FIT_CENTER ────────────────────────────────────────────
        // Scale image to fit entirely inside view, preserving aspect ratio.
        // Centres the image; leaves letterbox/pillarbox gaps.
        case ScaleType::FIT_CENTER: {
            float scale = (imgAR > viewAR) ? w / imgW : h / imgH;
            dw = imgW * scale;
            dh = imgH * scale;
            dx = x + (w - dw) * 0.5f;
            dy = y + (h - dh) * 0.5f;
            break;
        }

        // ── CENTER_CROP ───────────────────────────────────────────
        // Scale image so it fills the view completely.
        // Crops the excess from the center. No letterboxing.
        case ScaleType::CENTER_CROP: {
            float scale = (imgAR > viewAR) ? h / imgH : w / imgW;
            float sw    = imgW * scale;
            float sh    = imgH * scale;
            // UV crop: cut equal margins from each side
            float cropX = (sw - w) / sw * 0.5f;
            float cropY = (sh - h) / sh * 0.5f;
            u0 = cropX;        v0 = cropY;
            u1 = 1.0f - cropX; v1 = 1.0f - cropY;
            // draw rect fills the view
            break;
        }

        // ── FIT_XY ────────────────────────────────────────────────
        // Stretch to fill view exactly — no aspect preservation.
        case ScaleType::FIT_XY:
            break;  // defaults already correct

        // ── FIT_INSIDE ────────────────────────────────────────────
        // Scale down only if image is larger than view; otherwise natural size.
        case ScaleType::FIT_INSIDE: {
            float scale = 1.0f;
            if(imgW > w || imgH > h)
                scale = (imgAR > viewAR) ? w / imgW : h / imgH;
            dw = imgW * scale;
            dh = imgH * scale;
            dx = x + (w - dw) * 0.5f;
            dy = y + (h - dh) * 0.5f;
            break;
        }

        // ── CENTER ────────────────────────────────────────────────
        // Natural pixel size, centered in view.
        case ScaleType::CENTER:
            dw = (float)imgW;
            dh = (float)imgH;
            dx = x + (w - dw) * 0.5f;
            dy = y + (h - dh) * 0.5f;
            break;

        // ── TOP_LEFT ──────────────────────────────────────────────
        // Natural pixel size, top-left aligned.
        case ScaleType::TOP_LEFT:
            dw = (float)imgW;
            dh = (float)imgH;
            dx = x; dy = y;
            break;
    }
}

// ── draw ──────────────────────────────────────────────────────────────────────
void ImageView::draw() {
    if(!visible || !texture) {
        // No texture — draw background placeholder
        if(!visible) return;
        View::draw();
        return;
    }

    View::draw();   // draws shadow, border, background behind the image

    int bl = baseLayer();   // elevated when dragging

    float dx, dy, dw, dh, u0, v0, u1, v1;
    computeRects(dx, dy, dw, dh, u0, v0, u1, v1);

    Color c = tint.withAlpha(tint.a * alpha);
    gBatch.quad(dx, dy, dw, dh,
                u0, v0, u1, v1,
                c, c, c, c,
                MODE_IMAGE, cornerRadius,
                texture, bl);
}

ImageView::~ImageView() {
    if(ownsTexture && texture) glDeleteTextures(1, &texture);
}
