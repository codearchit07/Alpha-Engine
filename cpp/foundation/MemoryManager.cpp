// =============================================================================
// engine/MemoryManager.cpp
// =============================================================================
#include "MemoryManager.h"

// ── Global allocator instances ────────────────────────────────────────────────
DynamicArena gFrameArena;
DynamicArena gLoadArena;
DynamicArena gPersistArena;
TrackedHeap  gHeap;

// =============================================================================
// MemoryManager_init
// =============================================================================
// Calls init() on each arena with its slab-size hint.  No OS memory is
// reserved here — slabs are mmap'd on the first alloc that needs one, and
// "Memory allocated <n>" is logged at that point.
// =============================================================================
void MemoryManager_init() {
    gFrameArena  .init(kFrameSlabSize,   "FrameArena");
    gLoadArena   .init(kLoadSlabSize,    "LoadArena");
    gPersistArena.init(kPersistSlabSize, "PersistArena");
    MM_LOGI("Init — slab hints: Frame=%zuKB Load=%zuKB Persist=%zuKB",
            kFrameSlabSize/1024, kLoadSlabSize/1024, kPersistSlabSize/1024);
    MM_LOGI("Arenas start empty; OS memory allocated on first use");
}

// =============================================================================
// MemoryManager_destroy
// =============================================================================
void MemoryManager_destroy() {
    MemoryManager_logStats();
    if (gHeap.liveCount() > 0)
        MM_LOGW("Destroy: %d live heap allocs (%.1fKB) — possible leak",
                gHeap.liveCount(), (float)gHeap.liveBytes()/1024.f);

    gHeap.flushCache();       // return cached free blocks to the OS
    gFrameArena  .destroy();
    gLoadArena   .destroy();
    gPersistArena.destroy();
    MM_LOGI("Destroyed");
}

// =============================================================================
// MemoryManager_beginFrame
// =============================================================================
// Resets gFrameArena — moves all slabs into the reuse pool (O(1)).
// Physical pages stay warm so the next frame reuses them with zero OS cost.
// No decommit here: frame slabs are needed again in ~16 ms.
// =============================================================================
void MemoryManager_beginFrame() {
    gFrameArena.reset();
    // No decommit: slabs must stay hot for immediate reuse next frame.
}

// =============================================================================
// MemoryManager_endLoad
// =============================================================================
// Called once after scene loading is complete.
// 1. reset()    — moves load-arena slabs into the reuse pool.
// 2. decommit() — returns physical page frames to the OS via MADV_DONTNEED.
//                 If another scene is loaded later, slabs are re-faulted in
//                 on first write (lazy recommit) and "Memory allocated" fires
//                 again only if the pooled slabs are not large enough.
// =============================================================================
void MemoryManager_endLoad() {
    MM_LOGI("Load arena end — used=%zuKB cap=%zuKB active=%d pooled=%d",
            gLoadArena.used()/1024, gLoadArena.cap()/1024,
            gLoadArena.activeSlabs(), gLoadArena.pooledSlabs());
    gLoadArena.reset();
    gLoadArena.decommit();   // release physical pages; pooled slabs reuse on next load
}

// =============================================================================
// MemoryManager_logStats
// =============================================================================
void MemoryManager_logStats() {
    auto logArena = [](const DynamicArena& a) {
        MM_LOGI("[%s] used=%4zuKB peak=%4zuKB cap=%4zuKB active=%d pooled=%d",
                a.name(),
                a.used()/1024, a.peak()/1024, a.cap()/1024,
                a.activeSlabs(), a.pooledSlabs());
    };
    logArena(gFrameArena);
    logArena(gLoadArena);
    logArena(gPersistArena);
    gHeap.logStats("TrackedHeap");
}
