#pragma once
#include "View.h"
#include <GLES2/gl2.h>

// Forward-declare stbi — implementation is in engine/TextureCache.cpp
extern "C" unsigned char* stbi_load_from_memory(
    const unsigned char*, int, int*, int*, int*, int);
extern "C" void stbi_image_free(void*);

// ── ScaleType ─────────────────────────────────────────────────────────────────
// Controls how the image fits inside the view bounds — mirrors Android ImageView.
enum class ScaleType {
    // Fill the view completely; image may be cropped (centre crop)
    CENTER_CROP,
    // Fit the whole image inside; letterbox/pillarbox if needed (default)
    FIT_CENTER,
    // Stretch to fill view exactly (no aspect preservation)
    FIT_XY,
    // Scale down only if larger than view; otherwise center at natural size
    FIT_INSIDE,
    // Natural pixel size, centred
    CENTER,
    // Natural pixel size, top-left origin
    TOP_LEFT,
};

class ImageView : public View {
public:
    VIEW_COVARIANT(ImageView)

    GLuint    texture   = 0;
    int       imgW      = 0, imgH = 0;   // natural pixel dimensions
    Color     tint      = Color::WHITE;
    ScaleType scaleType = ScaleType::FIT_CENTER;

    // Load from raw bytes (PNG/JPEG)
    bool loadFromMemory(unsigned char* data, int len);

    // The GL context was lost: the texture handle belongs to the dead context. Forget it WITHOUT glDelete (the same number may
    // name a live object of the new context); the next loadFromMemory() uploads a fresh texture.
    void forgetTexture() { texture = 0; ownsTexture = false; }

    // Assign a pre-uploaded GL texture (supply natural dimensions for correct scaling)
    ImageView& setTexture(GLuint tex, int natW=0, int natH=0) {
        texture=tex; imgW=natW; imgH=natH; MARK_DIRTY; return *this;
    }
    ImageView& setTint(Color c)          { tint=c;       MARK_DIRTY; return *this; }
    ImageView& setScaleType(ScaleType s) { scaleType=s;  MARK_DIRTY; return *this; }

    void draw() override;
    ~ImageView() override;

private:
    bool ownsTexture = false;

    // Returns UV rect {u0,v0,u1,v1} and draw rect {dx,dy,dw,dh} for the given scaleType
    void computeRects(float& dx, float& dy, float& dw, float& dh,
                      float& u0, float& v0, float& u1, float& v1) const;
};
