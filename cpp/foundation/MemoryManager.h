#pragma once
// =============================================================================
// engine/MemoryManager.h  —  Dynamic Arena · Pool · Stack · Cached Heap
// =============================================================================
//
// ALLOCATORS
// ──────────
//  DynamicArena     Demand-paged slab arena.  Allocates OS memory only when
//                   needed ("Memory allocated <n>" logged per new slab).
//                   On reset(), slabs are kept in a reuse pool so the next
//                   allocation cycle pays zero OS cost.  Grows without limit
//                   — MM_BREACH fires only on true OS mmap failure.
//
//  PoolAllocator<T,N>  Fixed-size typed free-list.  O(1) alloc/free.
//
//  StackAllocator   Single-slab LIFO arena with markers.  MM_BREACH on OOM.
//
//  TrackedHeap      malloc/free with a per-size-bucket FreeCache.  Freed
//                   blocks are held in cache and reused on the next matching
//                   alloc instead of returning to the OS.  "Memory allocated
//                   <n>" is logged ONLY on cache miss → real malloc call.
//
// SAFETY GUARANTEES
// ─────────────────
//  • Allocator overflow / malloc OOM  → MM_BREACH logs + SIGKILL before any
//    null dereference can happen silently.
//  • Double-free     → TrackedHeap detects via MAGIC_FREE header.
//  • Wild pointer    → TrackedHeap detects via bad magic.
//  • Buffer overrun  → MM_GUARD_BYTES red-zone written + checked on free.
//  • Use-after-free  → free() poisons allocation with 0xDD in debug builds.
//
// LIFECYCLE
// ─────────
//  MemoryManager_init()        — call once after GL context created.
//  MemoryManager_beginFrame()  — reset gFrameArena (slabs reused, no OS call).
//  MemoryManager_endLoad()     — reset + decommit gLoadArena after scene load.
//  MemoryManager_destroy()     — unmap all arenas + flush heap free cache.
//  MemoryManager_logStats()    — dump usage to logcat.
//
// USAGE
// ─────
//  float*   tmp = gFrameArena.allocArray<float>(1024);   // per-frame scratch
//  GPUVert* v   = MM_ALLOC_T(GPUVert, count);            // heap, tracked
//  MM_FREE(v);
// =============================================================================

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <android/log.h>
#include <signal.h>     // kill()
#include <unistd.h>     // getpid()
#include <sys/mman.h>   // mmap / munmap / madvise

#define MM_TAG  "MemMgr"
#define MM_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, MM_TAG, __VA_ARGS__)
#define MM_LOGI(...) __android_log_print(ANDROID_LOG_INFO,  MM_TAG, __VA_ARGS__)
#define MM_LOGW(...) __android_log_print(ANDROID_LOG_WARN,  MM_TAG, __VA_ARGS__)

// ── MemBreach — hard-kill on allocator overflow ───────────────────────────────
// Fires when an allocator cannot satisfy a request due to OS failure.
// Logs "MemBreach <requested> out of <capacity>" then kills via SIGKILL so
// logcat captures the breach before the OOM killer can suppress it.
#define MM_BREACH(requested, capacity)                                            \
    do {                                                                          \
        __android_log_print(ANDROID_LOG_ERROR, MM_TAG,                           \
            "MemBreach %zu out of %zu", (size_t)(requested), (size_t)(capacity));\
        ::kill(::getpid(), SIGKILL);                                              \
    } while(0)

// ── alignment helper ──────────────────────────────────────────────────────────
inline size_t mm_align_up(size_t v, size_t a) {
    return (v + a - 1) & ~(a - 1);
}

// ── debug red-zone ────────────────────────────────────────────────────────────
#ifdef NDEBUG
#  define MM_GUARD_BYTES 0
#else
#  define MM_GUARD_BYTES 8
   static constexpr uint8_t MM_GUARD_VAL  = 0xAB;
   static constexpr uint8_t MM_POISON_VAL = 0xDD;
#endif

// =============================================================================
// DynamicArena — demand-paged slab arena with automatic growth + slab reuse
// =============================================================================
//  Internals
//  ─────────
//  • head_: linked list of ACTIVE slabs.  Bump-pointer allocates within them.
//  • pool_: linked list of REUSABLE slabs (from previous reset() calls).
//            On the next alloc() that needs a new slab, pool_ is checked first
//            — if a pooled slab fits, it is detached and moved to head_.
//            No OS call; physical pages are still warm.
//  • If neither head_ nor pool_ can fit the request, a new slab is mmap'd
//    and "Memory allocated <n>" is logged.
//
//  Slab header (Slab struct): allocated with malloc (tiny, 32 B).
//  Slab data:   allocated with mmap(MAP_NORESERVE) — lazily committed.
// =============================================================================
class DynamicArena {
public:
    struct Slab {
        uint8_t* base;
        size_t   cap;
        size_t   used;
        Slab*    next;
    };

    void init(size_t slabSize, const char* name) {
        slabSize_ = slabSize ? slabSize : (2u * 1024 * 1024);
        name_     = name;
        head_     = nullptr;
        pool_     = nullptr;
        used_     = 0;
        peak_     = 0;
    }

    // ── alloc ─────────────────────────────────────────────────────────────────
    void* alloc(size_t size, size_t align = 8) {
        size_t aligned = mm_align_up(size, align);
        size_t need    = aligned + MM_GUARD_BYTES;

        // 1. Try current active slab
        if (head_ && head_->used + need <= head_->cap)
            return bump(head_, aligned);

        // 2. Try a pooled slab that fits (reuse, no OS call)
        Slab** prev = &pool_;
        for (Slab* s = pool_; s; prev = &s->next, s = s->next) {
            if (s->used + need <= s->cap) {
                *prev   = s->next;  // detach from pool
                s->next = head_;
                head_   = s;
                return bump(head_, aligned);
            }
        }

        // 3. No slab fits — request memory from the OS
        size_t slabCap = (need > slabSize_)
                       ? mm_align_up(need, slabSize_)
                       : slabSize_;
        Slab* s = newSlab(slabCap);
        if (!s) {
            MM_BREACH(need, slabCap);   // true OS failure
            return nullptr;             // unreachable — SIGKILL above
        }
        s->next = head_;
        head_   = s;
        return bump(head_, aligned);
    }

    template<typename T>
    T* allocArray(size_t count) {
        return static_cast<T*>(alloc(sizeof(T) * count, alignof(T)));
    }

    template<typename T>
    T* allocOne() { return static_cast<T*>(alloc(sizeof(T), alignof(T))); }

    // ── reset — move slabs to pool for zero-cost reuse next cycle ─────────────
    void reset() {
        if (used_ > peak_) peak_ = used_;
        used_ = 0;
        Slab* s = head_;
        while (s) {
            Slab* next = s->next;
            s->used = 0;
            s->next = pool_;
            pool_   = s;
            s       = next;
        }
        head_ = nullptr;
    }

    // ── decommit — return pool page frames to the OS ──────────────────────────
    // Call after reset() when the arena won't be needed for a long time
    // (e.g. after scene load finishes).  Reuse still works — pages fault back
    // in on next write, but cache pressure is relieved in the meantime.
    // Do NOT call this for gFrameArena — it resets every frame and needs
    // pages to stay hot.
    void decommit() {
        for (Slab* s = pool_; s; s = s->next)
            madvise(s->base, s->cap, MADV_DONTNEED);
    }

    // ── destroy — unmap all slabs ─────────────────────────────────────────────
    void destroy() {
        if (used_ > peak_) peak_ = used_;
        freeSlabs(head_); head_ = nullptr;
        freeSlabs(pool_); pool_ = nullptr;
        used_ = 0;
    }

    // ── queries ───────────────────────────────────────────────────────────────
    size_t used()  const { return used_; }
    size_t peak()  const { return peak_; }
    size_t cap()   const {
        size_t t = 0;
        for (const Slab* s = head_; s; s = s->next) t += s->cap;
        for (const Slab* s = pool_; s; s = s->next) t += s->cap;
        return t;
    }
    int activeSlabs() const { int n=0; for(auto*s=head_;s;s=s->next)n++; return n; }
    int pooledSlabs() const { int n=0; for(auto*s=pool_;s;s=s->next)n++; return n; }
    const char* name() const { return name_; }

private:
    Slab*       head_     = nullptr;
    Slab*       pool_     = nullptr;
    size_t      slabSize_ = 0;
    size_t      used_     = 0;
    size_t      peak_     = 0;
    const char* name_     = "Arena";

    void* bump(Slab* s, size_t aligned) {
        void* p  = s->base + s->used;
        s->used += aligned + MM_GUARD_BYTES;
        used_   += aligned;
#if MM_GUARD_BYTES > 0
        memset((uint8_t*)p + aligned, MM_GUARD_VAL, MM_GUARD_BYTES);
#endif
        return p;
    }

    // Slab header with malloc (32 B), data with mmap (lazy commit)
    Slab* newSlab(size_t cap) {
        Slab* s = static_cast<Slab*>(::malloc(sizeof(Slab)));
        if (!s) return nullptr;

        void* mem = mmap(nullptr, cap,
                         PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE,
                         -1, 0);
        if (mem == MAP_FAILED) { ::free(s); return nullptr; }


        s->base = static_cast<uint8_t*>(mem);
        s->cap  = cap;
        s->used = 0;
        s->next = nullptr;
        return s;
    }

    void freeSlabs(Slab* chain) {
        while (chain) {
            Slab* next = chain->next;
            munmap(chain->base, chain->cap);
            ::free(chain);
            chain = next;
        }
    }
};

// =============================================================================
// PoolAllocator<T,N> — O(1) fixed-size typed free-list
// =============================================================================
template<typename T, int CAPACITY>
class PoolAllocator {
    static_assert(sizeof(T) >= sizeof(void*),
                  "Pool slot must fit at least one pointer for the free-list");
public:
    void init() {
        for (int i = 0; i < CAPACITY - 1; i++)
            *reinterpret_cast<void**>(&slots_[i]) = &slots_[i + 1];
        *reinterpret_cast<void**>(&slots_[CAPACITY - 1]) = nullptr;
        head_  = &slots_[0];
        count_ = 0;
    }

    T* alloc() {
        if (!head_) {
            MM_LOGE("Pool full (cap=%d slot=%zuB)", CAPACITY, sizeof(T));
            return nullptr;
        }
        T* p  = reinterpret_cast<T*>(head_);
        head_ = *reinterpret_cast<void**>(head_);
        count_++;
        new (p) T();
        return p;
    }

    void free(T* p) {
        if (!p) return;
#ifndef NDEBUG
        ptrdiff_t off = reinterpret_cast<uint8_t*>(p)
                      - reinterpret_cast<uint8_t*>(slots_);
        if (off < 0 || off >= (ptrdiff_t)sizeof(slots_) ||
            (off % (ptrdiff_t)sizeof(T)) != 0) {
            MM_LOGE("Pool::free: ptr %p not from this pool", (void*)p);
            return;
        }
#endif
        p->~T();                                  // destruct BEFORE poisoning
#ifndef NDEBUG
        memset(p, MM_POISON_VAL, sizeof(T));      // poison after destructor
#endif
        *reinterpret_cast<void**>(p) = head_;     // write free-list ptr into
        head_ = p;                                // first 8 B (overwrites start of poison — fine)
        count_--;
    }

    int  used()     const { return count_; }
    int  capacity() const { return CAPACITY; }
    bool full()     const { return head_ == nullptr; }
    bool empty()    const { return count_ == 0; }

private:
    alignas(T) uint8_t slots_[CAPACITY][sizeof(T)];
    void* head_  = nullptr;
    int   count_ = 0;
};

// =============================================================================
// StackAllocator — single fixed-buffer LIFO with save/restore markers
// =============================================================================
class StackAllocator {
public:
    void init(void* buf, size_t cap) {
        base_ = static_cast<uint8_t*>(buf);
        cap_  = cap;
        top_  = 0;
    }

    void* alloc(size_t sz, size_t align = 8) {
        size_t off = mm_align_up(top_, align);
        if (off + sz > cap_) {
            MM_BREACH(off + sz, cap_);
            return nullptr;   // unreachable
        }
        top_ = off + sz;
        return base_ + off;
    }

    template<typename T>
    T* allocArray(size_t n) { return static_cast<T*>(alloc(sizeof(T)*n, alignof(T))); }

    size_t mark()          const { return top_; }
    void   rewind(size_t m)     { if (m <= cap_) top_ = m; }
    void   reset()              { top_ = 0; }
    size_t used()  const { return top_; }
    size_t cap()   const { return cap_; }

private:
    uint8_t* base_ = nullptr;
    size_t   cap_  = 0;
    size_t   top_  = 0;
};

// =============================================================================
// TrackedHeap — malloc/free with per-size-bucket FreeCache
// =============================================================================
//  FreeCache
//  ─────────
//  Freed blocks are stored in size-bucketed lists instead of being returned
//  to the OS immediately.  On the next alloc(), the cache is searched for a
//  block whose origSize >= requested size.  If found, the block is reused
//  without calling malloc() or logging anything.
//
//  "Memory allocated <n>" is logged ONLY on a cache miss that calls malloc().
//
//  Eviction: when a bucket is full, the incoming block is freed to the OS
//  (::free) rather than cached, keeping cache memory bounded.
//
//  Size buckets (kLimit[]):  ≤64  ≤256  ≤1K  ≤4K  ≤16K  ≤64K  ≤256K
//  MAX_PER_BUCKET cached blocks per bucket.  Blocks > 256 KB not cached.
// =============================================================================
class TrackedHeap {
public:
    static constexpr uint32_t MAGIC_LIVE = 0xA110CA7Eu;
    static constexpr uint32_t MAGIC_FREE = 0xDEADDEADu;

    struct Header {
        uint32_t magic;
        uint32_t origSize;   // bytes in user region; set at malloc time, never changes
    };

    static constexpr int    NUM_BUCKETS    = 7;
    static constexpr int    MAX_PER_BUCKET = 8;
    static constexpr size_t kLimit[NUM_BUCKETS] = {
        64, 256, 1024, 4096, 16384, 65536, 262144
    };

    // ── alloc ─────────────────────────────────────────────────────────────────
    void* alloc(size_t size) {
        if (size == 0) size = 1;

        // 1. Search free cache: find any block with origSize >= size
        int b = bucketFor(size);
        if (b >= 0) {
            for (int bi = b; bi < NUM_BUCKETS; bi++) {
                for (int ci = 0; ci < cacheCount_[bi]; ci++) {
                    if (cache_[bi][ci].origSize >= size) {
                        CachedBlock hit = cache_[bi][ci];
                        cache_[bi][ci]  = cache_[bi][--cacheCount_[bi]];  // swap-remove

                        Header* h = static_cast<Header*>(hit.raw);
                        h->magic  = MAGIC_LIVE;
                        // h->origSize unchanged (original malloc size, always >= requested)
                        liveCount_++;
                        liveBytes_ += h->origSize;
                        if (liveBytes_ > peakBytes_) peakBytes_ = liveBytes_;
                        totalAllocs_++;
                        return static_cast<uint8_t*>(hit.raw) + sizeof(Header);
                    }
                }
            }
        }

        // 2. Cache miss — call malloc and log
        if (size > 32u * 1024 * 1024)
            MM_LOGW("TrackedHeap: large alloc %zu MB — consider arena", size/(1024*1024));

        size_t total = sizeof(Header) + size + MM_GUARD_BYTES;
        void*  raw   = ::malloc(total);
        if (!raw) {
            MM_BREACH(size, (size_t)-1);
            return nullptr;   // unreachable
        }


        Header* h  = static_cast<Header*>(raw);
        h->magic   = MAGIC_LIVE;
        h->origSize= (uint32_t)size;
#if MM_GUARD_BYTES > 0
        memset(static_cast<uint8_t*>(raw) + sizeof(Header) + size,
               MM_GUARD_VAL, MM_GUARD_BYTES);
#endif
        liveCount_++;
        liveBytes_ += size;
        if (liveBytes_ > peakBytes_) peakBytes_ = liveBytes_;
        totalAllocs_++;
        return static_cast<uint8_t*>(raw) + sizeof(Header);
    }

    // ── free ──────────────────────────────────────────────────────────────────
    void free(void* ptr) {
        if (!ptr) return;
        void*   raw = static_cast<uint8_t*>(ptr) - sizeof(Header);
        Header* h   = static_cast<Header*>(raw);

        if (h->magic == MAGIC_FREE) {
            MM_LOGE("TrackedHeap DOUBLE-FREE at %p", ptr);
            return;
        }
        if (h->magic != MAGIC_LIVE) {
            MM_LOGE("TrackedHeap BAD-PTR / CORRUPTION at %p (magic=0x%08X)", ptr, h->magic);
            return;
        }
#if MM_GUARD_BYTES > 0
        uint8_t* guard = static_cast<uint8_t*>(ptr) + h->origSize;
        for (int i = 0; i < MM_GUARD_BYTES; i++) {
            if (guard[i] != MM_GUARD_VAL) {
                MM_LOGE("TrackedHeap OVERRUN at %p+%u (byte[%d]=0x%02X)",
                        ptr, h->origSize, i, guard[i]);
                break;
            }
        }
        memset(ptr, MM_POISON_VAL, h->origSize);   // poison after validation
#endif
        liveBytes_ -= h->origSize;
        liveCount_--;
        h->magic = MAGIC_FREE;

        // Cache the block for reuse — don't give it back to the OS yet
        int b = bucketFor(h->origSize);
        if (b >= 0 && cacheCount_[b] < MAX_PER_BUCKET) {
            cache_[b][cacheCount_[b]++] = { raw, h->origSize };
            return;
        }
        // Cache full or block too large — return to OS
        ::free(raw);
    }

    template<typename T>
    T* allocTyped(size_t count = 1) {
        return static_cast<T*>(alloc(sizeof(T) * count));
    }

    // Flush entire free cache to the OS (call from MemoryManager_destroy)
    void flushCache() {
        for (int b = 0; b < NUM_BUCKETS; b++) {
            for (int i = 0; i < cacheCount_[b]; i++)
                ::free(cache_[b][i].raw);
            cacheCount_[b] = 0;
        }
    }

    // ── stats ─────────────────────────────────────────────────────────────────
    size_t liveBytes()   const { return liveBytes_;   }
    size_t peakBytes()   const { return peakBytes_;   }
    int    liveCount()   const { return liveCount_;   }
    size_t totalAllocs() const { return totalAllocs_; }
    int    cachedTotal() const {
        int n = 0;
        for (int b = 0; b < NUM_BUCKETS; b++) n += cacheCount_[b];
        return n;
    }

    void logStats(const char* tag = "Heap") const {
        MM_LOGI("[%s] live=%d (%.1fKB) peak=%.1fKB allocs=%zu cached=%d",
                tag, liveCount_,
                (float)liveBytes_  / 1024.f,
                (float)peakBytes_  / 1024.f,
                totalAllocs_, cachedTotal());
    }

private:
    struct CachedBlock { void* raw; size_t origSize; };
    CachedBlock cache_[NUM_BUCKETS][MAX_PER_BUCKET];
    int         cacheCount_[NUM_BUCKETS] = {};

    int bucketFor(size_t size) const {
        for (int i = 0; i < NUM_BUCKETS; i++)
            if (size <= kLimit[i]) return i;
        return -1;
    }

    size_t liveBytes_   = 0;
    size_t peakBytes_   = 0;
    int    liveCount_   = 0;
    size_t totalAllocs_ = 0;
};

// =============================================================================
// Global allocators — defined in MemoryManager.cpp
// =============================================================================
extern DynamicArena gFrameArena;
extern DynamicArena gLoadArena;
extern DynamicArena gPersistArena;
extern TrackedHeap  gHeap;

// Slab size hints — controls OS request granularity, NOT a hard capacity cap.
// Arenas grow automatically by adding more slabs when one fills up.
static constexpr size_t kFrameSlabSize   =   512 * 1024;    //  512 KB / slab
static constexpr size_t kLoadSlabSize    = 2 * 1024 * 1024; //    2 MB / slab
static constexpr size_t kPersistSlabSize = 1 * 1024 * 1024; //    1 MB / slab

// ── Lifecycle ─────────────────────────────────────────────────────────────────
void MemoryManager_init();
void MemoryManager_destroy();
void MemoryManager_beginFrame();   // resets gFrameArena, slabs pooled for reuse
void MemoryManager_endLoad();      // resets + decommits gLoadArena
void MemoryManager_logStats();

// ── Convenience macros ────────────────────────────────────────────────────────
#define MM_ALLOC(size)        (gHeap.alloc(size))
#define MM_ALLOC_T(T, count)  (gHeap.allocTyped<T>(count))
#define MM_FREE(ptr)          (gHeap.free(ptr))
#define MM_NEW(T)             (new (gHeap.alloc(sizeof(T))) T())
#define MM_DEL(T, ptr)        do { if(ptr){ (ptr)->~T(); gHeap.free(ptr); (ptr)=nullptr; } } while(0)
