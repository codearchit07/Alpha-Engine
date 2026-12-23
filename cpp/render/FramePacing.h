#pragma once
// =============================================================================
// render/FramePacing.h  -  frame pacing and dynamic resolution (engine_config.toml [Render])
// =============================================================================
//   beginFrame(dt)  call at the start of a frame, OUTSIDE the simulation lock: waits until the GPU has finished the frame submitted
//                   render.maxFramesInFlight frames ago (a GL fence per frame), so with vsync off the CPU cannot queue frames far ahead of the
//                   GPU - the queue is the input lag; then lets dynamic resolution adapt the 3D scene resolution to the GPU load.
//   endFrame()      call right after the frame's last GL command: flushes and inserts this frame's fence.
// Both are no-ops where the settings say so (maxFramesInFlight = 0, dynamicResolution = false) or the driver has no fence sync.
namespace FramePacing {
void beginFrame(float frameDt);
void endFrame();
void onContextLost();     // the fences are gone with the context
}
