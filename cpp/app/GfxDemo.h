// app/GfxDemo.h - hooks of the visual demo of the new graphics module. Compiled in only with -DALPHA_GFX_DEMO (GFXDEMO=1 ./buildA7.sh);
// a normal build has none of this code. All calls are on the GL thread.
#pragma once
namespace gfxdemo {
void onContext();                 // a GL context is current (first one or a recreated one)
void onResize(int w, int h);      // surface size
void render(float dtSeconds);     // one frame: clear + draw the demo scene (the host swaps afterwards)
void shutdown();
// Sky A/B measurement (default ON, about 39 s): after a 3 s warmup twelve 3 s windows with six conditions in the order off,full,first,tiny,last,quad,quad,last,
// tiny,first,full,off (sun off): off = no Sky pass; full = the dome after the opaque scene (normal); first = the dome BEFORE the opaque scene; tiny = one small
// triangle after the opaque scene; last = the dome after the blended glass; quad = a 2-triangle far-plane quad. Per window and in a final comparison it logs the GPU
// execution time of every frame (GL_EXT_disjoint_timer_query time-elapsed queries, when the driver has the extension) and the time between frames, WITHOUT glFinish
// inside the windows. Afterwards the sky stays on with the sun. setSkyAb(false) disables it (also resets the measurement).
void setSkyAb(bool enabled);
// Test hook: how GL extension functions are resolved (default: eglGetProcAddress found with dlopen("libEGL.so")). Resets the GPU timer state.
using ProcResolver = void* (*)(const char*);
void setGlProcResolver(ProcResolver r);
}
