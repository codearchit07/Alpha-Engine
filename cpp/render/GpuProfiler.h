// render/GpuProfiler.h — GPU time per frame for the profiler box (foundation/Profiler.h)
// EXT_disjoint_timer_query when the driver has it: two query segments per frame (shadow passes / everything else), read back a few
// frames later so nothing ever stalls. Without the extension it falls back to timing a glFinish() every few frames.
// Everything here runs on the GL thread and does nothing while Prof::enabled() is false.
#pragma once
#include "foundation/Profiler.h"

namespace GpuProf {
void beginFrame();                 // first thing of the frame: reads back finished queries
void segment(Prof::Gpu seg);       // the GPU work submitted from here on belongs to `seg` (ends the previous segment)
void endFrame();                   // last GL work of the frame has been submitted
}
