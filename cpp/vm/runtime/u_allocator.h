#ifndef U_ALLOCATOR_H
#define U_ALLOCATOR_H

#include "u_syscall.h"
#include "u_memory.h"

namespace u {

constexpr usize U_ALIGN       = 16;
constexpr usize U_ARENA_CHUNK = 2 * 1024 * 1024;
constexpr usize U_NUM_BINS    = 32;

namespace detail {

struct BlockHeader {
    usize size;
    BlockHeader* next;
    BlockHeader* prev;
};

struct BlockFooter {
    usize size;
};

inline usize block_size(BlockHeader* h) { return h->size & ~(usize)1; }
inline bool  block_used(BlockHeader* h) { return h->size & 1; }
inline void  block_set_used(BlockHeader* h, bool used) {
    h->size = block_size(h) | (used ? (usize)1 : (usize)0);
}

inline usize align_up(usize n, usize a) { return (n + (a - 1)) & ~(a - 1); }

inline usize bin_index(usize size) {
    usize idx = 0;
    usize s = size >> 4;
    while (s && idx < U_NUM_BINS - 1) { s >>= 1; idx++; }
    return idx;
}

struct Heap {
    BlockHeader* bins[U_NUM_BINS];
};

inline Heap& heap() {
    static Heap h{};
    return h;
}

// The heap is one shared structure (blocks freed by a different thread than allocated them are normal: std::function
// jobs, shared_ptr packets). It is therefore protected by a spin lock -- but only once a second thread exists, so a
// single-threaded program pays one relaxed load per call. u::enable_multithreading() must run BEFORE the first
// extra thread is started (the thread pool does that).
inline int& mt_flag()   { static int f = 0; return f; }
inline int& lock_word() { static int l = 0; return l; }
struct LockGuard {
    bool on;
    LockGuard() {
        on = __atomic_load_n(&mt_flag(), __ATOMIC_RELAXED) != 0;
        if (on) while (__atomic_exchange_n(&lock_word(), 1, __ATOMIC_ACQUIRE)) { while (__atomic_load_n(&lock_word(), __ATOMIC_RELAXED)) { } }
    }
    ~LockGuard() { if (on) __atomic_store_n(&lock_word(), 0, __ATOMIC_RELEASE); }
};

inline BlockFooter* footer_of(BlockHeader* h) {
    return (BlockFooter*)((u8*)h + sizeof(BlockHeader) + block_size(h));
}

inline void bin_remove(BlockHeader* b) {
    usize idx = bin_index(block_size(b));
    if (b->prev) b->prev->next = b->next; else heap().bins[idx] = b->next;
    if (b->next) b->next->prev = b->prev;
    b->next = b->prev = nullptr;
}

inline void bin_insert(BlockHeader* b) {
    usize idx = bin_index(block_size(b));
    b->next = heap().bins[idx];
    b->prev = nullptr;
    if (heap().bins[idx]) heap().bins[idx]->prev = b;
    heap().bins[idx] = b;
}

inline bool request_chunk(usize min_size) {
    usize overhead = sizeof(BlockFooter) + sizeof(BlockHeader) * 2 + sizeof(BlockFooter);
    usize chunk_size = align_up(min_size + overhead, U_ARENA_CHUNK);

    void* mem = sys_mmap(nullptr, chunk_size, U_PROT_READ | U_PROT_WRITE,
                          U_MAP_PRIVATE | U_MAP_ANONYMOUS, -1, 0);
    if ((isize)mem == -1) return false;

    BlockFooter* leadSentinel = (BlockFooter*)mem;
    leadSentinel->size = 1;

    usize usable = chunk_size - overhead;
    BlockHeader* h = (BlockHeader*)((u8*)mem + sizeof(BlockFooter));
    h->size = usable;
    h->next = h->prev = nullptr;
    footer_of(h)->size = usable;
    bin_insert(h);

    BlockHeader* sentinel = (BlockHeader*)((u8*)footer_of(h) + sizeof(BlockFooter));
    sentinel->size = 1;
    sentinel->next = sentinel->prev = nullptr;
    return true;
}

}

inline void* u_malloc_nolock(usize size) {
    using namespace detail;
    if (size == 0) return nullptr;
    usize need = align_up(size, U_ALIGN);

    for (usize idx = bin_index(need); idx < U_NUM_BINS; ++idx) {
        for (BlockHeader* b = heap().bins[idx]; b; b = b->next) {
            if (block_size(b) < need) continue;

            bin_remove(b);
            usize remaining = block_size(b) - need;

            if (remaining >= sizeof(BlockHeader) + sizeof(BlockFooter) + U_ALIGN) {
                b->size = need;
                footer_of(b)->size = need;

                BlockHeader* rest = (BlockHeader*)(
                    (u8*)footer_of(b) + sizeof(BlockFooter));
                rest->size = remaining - sizeof(BlockHeader) - sizeof(BlockFooter);
                rest->next = rest->prev = nullptr;
                footer_of(rest)->size = block_size(rest);
                bin_insert(rest);
            }

            block_set_used(b, true);
            footer_of(b)->size = block_size(b) | 1;
            return (u8*)b + sizeof(BlockHeader);
        }
    }

    if (!request_chunk(need)) return nullptr;
    return u_malloc_nolock(size);
}

inline void u_free_nolock(void* ptr) {
    using namespace detail;
    if (!ptr) return;

    BlockHeader* b = (BlockHeader*)((u8*)ptr - sizeof(BlockHeader));
    block_set_used(b, false);
    footer_of(b)->size = block_size(b);

    BlockHeader* next = (BlockHeader*)((u8*)footer_of(b) + sizeof(BlockFooter));
    if (!block_used(next)) {
        bin_remove(next);
        b->size = block_size(b) + sizeof(BlockHeader) + sizeof(BlockFooter) + block_size(next);
        footer_of(b)->size = block_size(b);
    }

    BlockFooter* prevFooter = (BlockFooter*)((u8*)b - sizeof(BlockFooter));
    if (!(prevFooter->size & 1)) {
        usize prevSize = prevFooter->size & ~(usize)1;
        BlockHeader* prev = (BlockHeader*)((u8*)prevFooter - prevSize - sizeof(BlockHeader));
        bin_remove(prev);
        prev->size = block_size(prev) + sizeof(BlockHeader) + sizeof(BlockFooter) + block_size(b);
        footer_of(prev)->size = block_size(prev);
        b = prev;
    }

    bin_insert(b);
}

inline void  enable_multithreading() { __atomic_store_n(&detail::mt_flag(), 1, __ATOMIC_SEQ_CST); }
inline void* u_malloc(usize size) { detail::LockGuard g; return u_malloc_nolock(size); }
inline void  u_free(void* ptr)    { detail::LockGuard g; u_free_nolock(ptr); }

inline void* u_calloc(usize count, usize size) {
    usize total = count * size;
    void* p = u_malloc(total);
    if (p) memset(p, 0, total);
    return p;
}

inline void* u_realloc(void* ptr, usize new_size) {
    using namespace detail;
    if (!ptr) return u_malloc(new_size);
    if (new_size == 0) { u_free(ptr); return nullptr; }

    BlockHeader* b = (BlockHeader*)((u8*)ptr - sizeof(BlockHeader));
    usize old_size = block_size(b);
    if (old_size >= align_up(new_size, U_ALIGN)) return ptr;

    void* newp = u_malloc(new_size);
    if (!newp) return nullptr;
    memcpy(newp, ptr, old_size);
    u_free(ptr);
    return newp;
}

class Arena {
public:
    Arena() : base_(nullptr), size_(0), offset_(0) {}
    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;

    bool init(usize size) {
        size_ = detail::align_up(size, 4096);
        base_ = (u8*)sys_mmap(nullptr, size_, U_PROT_READ | U_PROT_WRITE,
                               U_MAP_PRIVATE | U_MAP_ANONYMOUS, -1, 0);
        if ((isize)base_ == -1) { base_ = nullptr; return false; }
        offset_ = 0;
        return true;
    }

    void* alloc(usize size, usize align = U_ALIGN) {
        usize aligned = detail::align_up(offset_, align);
        if (aligned + size > size_) return nullptr;
        void* p = base_ + aligned;
        offset_ = aligned + size;
        return p;
    }

    template <typename T>
    T* alloc_array(usize count) {
        return (T*)alloc(sizeof(T) * count, alignof(T));
    }

    void reset() { offset_ = 0; }
    usize used() const { return offset_; }
    usize capacity() const { return size_; }

    ~Arena() { if (base_) sys_munmap(base_, size_); }

private:
    u8* base_;
    usize size_;
    usize offset_;
};

class Pool {
public:
    Pool() : base_(nullptr), free_list_(nullptr), block_size_(0), capacity_(0) {}
    Pool(const Pool&) = delete;
    Pool& operator=(const Pool&) = delete;

    bool init(usize block_size, usize block_count) {
        block_size_ = block_size < sizeof(void*) ? sizeof(void*) : block_size;
        block_size_ = detail::align_up(block_size_, U_ALIGN);
        capacity_ = block_count;

        usize total = block_size_ * block_count;
        base_ = (u8*)sys_mmap(nullptr, total, U_PROT_READ | U_PROT_WRITE,
                               U_MAP_PRIVATE | U_MAP_ANONYMOUS, -1, 0);
        if ((isize)base_ == -1) { base_ = nullptr; return false; }

        free_list_ = (void**)base_;
        u8* cur = base_;
        for (usize i = 0; i + 1 < block_count; ++i) {
            *(void**)cur = cur + block_size_;
            cur += block_size_;
        }
        *(void**)cur = nullptr;
        return true;
    }

    void* alloc() {
        if (!free_list_) return nullptr;
        void* p = free_list_;
        free_list_ = (void**)*free_list_;
        return p;
    }

    void free(void* p) {
        if (!p) return;
        *(void**)p = free_list_;
        free_list_ = (void**)p;
    }

    ~Pool() { if (base_) sys_munmap(base_, block_size_ * capacity_); }

private:
    u8* base_;
    void** free_list_;
    usize block_size_;
    usize capacity_;
};

}

#endif

