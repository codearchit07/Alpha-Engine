#pragma once
// =============================================================================
// core/DirtyFlag.h  —  Lightweight "needs redraw" signal
// =============================================================================
// Any thread can call MARK_DIRTY to request a render.
// The GL thread calls DirtyFlag::consume() once per frame.
//
// In the multi-threaded engine the render thread runs continuously
// (GLSurfaceView RENDERMODE_CONTINUOUSLY) so this flag is informational only —
// it does not gate rendering.  It exists to preserve compatibility with any
// code that calls MARK_DIRTY and for future RENDERMODE_WHEN_DIRTY migration.
// =============================================================================

#include <atomic>

namespace DirtyFlag {

inline std::atomic<bool>& flag() {
    static std::atomic<bool> f{true};
    return f;
}

// Mark dirty from any thread
inline void mark()    { flag().store(true, std::memory_order_release); }

// Check and consume from GL thread (returns true if was dirty)
inline bool consume() {
    return flag().exchange(false, std::memory_order_acq_rel);
}

inline bool isDirty() { return flag().load(std::memory_order_acquire); }

} // namespace DirtyFlag

// Global macro alias — keeps existing MARK_DIRTY call sites unchanged
#ifndef MARK_DIRTY
#define MARK_DIRTY DirtyFlag::mark()
#endif
