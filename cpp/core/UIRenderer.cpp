#include "core/UIRenderer.h"
#include "core/Batch.h"

float gScreenW = 1920, gScreenH = 1080;
float gFrameDt = 0.016f;

void initRenderer() {
    gBatch.init();

    glEnable(GL_DEPTH_TEST);
    // Do NOT set glDepthFunc here — Renderer3D::beginScene() owns depth state.
    // Setting GL_LEQUAL globally then GL_LESS in beginScene() leaves inconsistent
    // state on some drivers. beginScene() sets everything it needs each frame.

    glClearColor(0.05f, 0.05f, 0.08f, 1.0f);
}

void setViewport(int w, int h) {
    glViewport(0, 0, w, h);
    gScreenW = gBatch.screenW = (float)w;
    gScreenH = gBatch.screenH = (float)h;
}

void beginFrame() {
    // CRITICAL: glDepthMask must be GL_TRUE before glClear(GL_DEPTH_BUFFER_BIT).
    // Renderer3D::endScene() sets glDepthMask(GL_FALSE) for UI rendering.
    // If that mask is still false here, the depth clear is silently ignored —
    // causing 3D scene to render against stale depth from the previous frame.
    // This is the root cause of the mirrored/flat ground bug on Samsung tablets.
    glDepthMask(GL_TRUE);

    // Use the sky background colour set by initRenderer().
    // This is the colour that shows through wherever the skydome is not drawn
    // (e.g. before the skydome texture is loaded, or on devices where the
    // skydome draw is skipped by the compat layer).
    // Do NOT hardcode black (0,0,0,1) here — that made the framebuffer stay
    // permanently black on Unisoc/Mali devices and was the original black-screen bug.
    glClearColor(0.05f, 0.05f, 0.08f, 1.0f);
    glViewport(0, 0, (int)gScreenW, (int)gScreenH);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gBatch.begin();
}

void endFrame() {
    gBatch.flush();
}



void drawShadow(float x, float y, float w, float h, float radius, float blur, Color c, int layer) {
    // Use default vertical offset (dy=4) matching Shadow struct default.
    gBatch.shadowQuad(x, y, w, h, 0.f, 4.f, blur, c, radius, layer);
}

void drawGradientV(float x,float y,float w,float h, Color top, Color bot, float r, int layer) {
    float mode = (r > 0) ? MODE_ROUND : MODE_SOLID;
    gBatch.quad(x,y,w,h, 0,0,1,1, top,top,bot,bot, mode, r, 0, layer);
}

void drawGradientH(float x,float y,float w,float h, Color left, Color right, float r, int layer) {
    float mode = (r > 0) ? MODE_ROUND : MODE_SOLID;
    gBatch.quad(x,y,w,h, 0,0,1,1, left,right,left,right, mode, r, 0, layer);
}
