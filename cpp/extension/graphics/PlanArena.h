// extension/graphics/PlanArena.h — per-frame bump arena that owns a FramePlan and everything it points to.
// Not thread-safe: used only under the extension's execution section. Trivially destructible types only.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <type_traits>
#include <vector>

namespace gfx {

class PlanArena {
public:
    void* allocate(size_t bytes, size_t align) {
        if (bytes == 0) bytes = 1;
        size_t pad = 0;
        if (!chunks_.empty()) pad = (align - (reinterpret_cast<uintptr_t>(chunks_.back().base) + used_) % align) % align;
        if (chunks_.empty() || used_ + pad + bytes > chunks_.back().size) {
            const size_t sz = bytes + align > kChunk ? bytes + align : kChunk;
            chunks_.push_back({std::unique_ptr<unsigned char[]>(new unsigned char[sz]), nullptr, sz});
            chunks_.back().base = chunks_.back().mem.get();
            used_ = 0;
            pad = (align - reinterpret_cast<uintptr_t>(chunks_.back().base) % align) % align;
        }
        void* p = chunks_.back().base + used_ + pad;
        used_ += pad + bytes;
        live_ += bytes;
        if (live_ > peak_) peak_ = live_;
        return p;
    }
    template <class T, class... A> T* create(A&&... a) {
        static_assert(std::is_trivially_destructible<T>::value, "arena objects are never destroyed");
        return new (allocate(sizeof(T), alignof(T))) T(static_cast<A&&>(a)...);
    }
    template <class T> T* createArray(uint32_t n) {
        static_assert(std::is_trivially_destructible<T>::value, "arena objects are never destroyed");
        T* p = static_cast<T*>(allocate(sizeof(T) * n, alignof(T)));
        for (uint32_t i = 0; i < n; ++i) new (p + i) T();
        return p;
    }
    void release() { chunks_.clear(); used_ = 0; live_ = 0; }   // frees every allocation; peak is kept
    uint64_t liveBytes() const { return live_; }
    uint64_t peakBytes() const { return peak_; }
private:
    static constexpr size_t kChunk = 4096;
    struct Chunk { std::unique_ptr<unsigned char[]> mem; unsigned char* base; size_t size; };
    std::vector<Chunk> chunks_;
    size_t used_ = 0;
    uint64_t live_ = 0, peak_ = 0;
};

}  // namespace gfx
