#pragma once
#include <GLES2/gl2.h>
#include "core/Batch.h"
#include "core/Color.h"

// Screen dimensions (set by setViewport)
extern float gScreenW, gScreenH;

// Per-frame delta time — set once in render(), read by any subsystem (e.g. ScrollView)
extern float gFrameDt;

void initRenderer();
void setViewport(int w, int h);
void beginFrame();
void endFrame();   // flushes batch

void drawShadow  (float x,float y,float w,float h, float radius, float blur,
                  Color c={0,0,0,0.35f}, int layer=0);
void drawGradientV(float x,float y,float w,float h, Color top, Color bot,
                   float radius=0, int layer=0);
void drawGradientH(float x,float y,float w,float h, Color left, Color right,
                   float radius=0, int layer=0);
