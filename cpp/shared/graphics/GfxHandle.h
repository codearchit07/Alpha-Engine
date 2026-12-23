// shared/graphics/GfxHandle.h — 64-bit opaque resource handles and the per-instance table that mints them.
// Layout (bits 63..0):  [ index:24 | generation:20 | instance:20 ].  All-zero is the null handle.
// Depends only on the C++ standard library.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace gfx {

constexpr uint32_t kIndexBits    = 24;
constexpr uint32_t kGenBits      = 20;
constexpr uint32_t kInstanceBits = 20;
constexpr uint32_t kMaxIndex      = (1u << kIndexBits) - 1;     // 16,777,215
constexpr uint32_t kMaxGeneration = (1u << kGenBits) - 1;       // 1,048,575 (generations run 1..max)
constexpr uint32_t kMaxInstanceId = (1u << kInstanceBits) - 1;  // 1,048,575 (ids run 1..max)

using InstanceId = uint32_t;

template <class Tag>
struct Handle {
    uint64_t bits = 0;

    constexpr Handle() = default;
    constexpr explicit Handle(uint64_t b) : bits(b) {}
    static constexpr Handle make(uint32_t index, uint32_t gen, InstanceId inst) {
        // Every field is masked: an out-of-range value can never spill into a neighbouring field and forge another handle.
        return Handle((uint64_t(index & kMaxIndex) << (kGenBits + kInstanceBits)) | (uint64_t(gen & kMaxGeneration) << kInstanceBits) | uint64_t(inst & kMaxInstanceId));
    }
    constexpr bool       valid() const      { return bits != 0; }
    constexpr uint32_t   index() const      { return uint32_t(bits >> (kGenBits + kInstanceBits)); }
    constexpr uint32_t   generation() const { return uint32_t((bits >> kInstanceBits) & kMaxGeneration); }
    constexpr InstanceId instance() const   { return InstanceId(bits & kMaxInstanceId); }
    constexpr uint64_t   debugBits() const  { return bits; }   // logs only; never feed back into the API
    constexpr bool operator==(const Handle& o) const { return bits == o.bits; }
    constexpr bool operator!=(const Handle& o) const { return bits != o.bits; }
};

struct TextureTag {};
struct MeshTag {};
struct SkinTag {};
struct FontTag {};
struct MaterialTag {};
struct GeometryTag {};
using TextureHandle  = Handle<TextureTag>;
using MeshHandle     = Handle<MeshTag>;
using SkinHandle     = Handle<SkinTag>;
using FontHandle     = Handle<FontTag>;
using MaterialHandle = Handle<MaterialTag>;
using GeometryHandle = Handle<GeometryTag>;   // vertex data uploaded to the backend (stage 8.2a)

enum class HandleCheck : uint8_t { Ok, Null, WrongInstance, BadIndex, Stale };

// Source of graphics-instance ids, OWNED BY THE HOST (there is no process-wide allocator). Instances that share one allocator
// get distinct ids, which is what lets an instance reject a handle minted by another. Instances created from different
// allocators are fully independent but may carry equal ids, so a foreign handle between them cannot be recognised.
// next() returns 0 once the range is exhausted; callers must treat 0 as failure.
//
// IDENTITY RULES (see cpp/docs/GraphicsIdentity.md)
//  * One allocator shared by every graphics instance of a process (or of a set of cooperating hosts) gives all of them distinct
//    ids; an instance then rejects any handle another of them minted, and an id is never reused while the allocator lives.
//  * The allocator must outlive every instance AND every handle that may still be used. A new allocator starts again at its
//    first id, so a stale handle from the old one can match a new instance's slot and generation.
//  * Independent hosts that must not share an allocator partition the 20-bit id space explicitly: InstanceIdAllocator(first, last)
//    with disjoint ranges. Allocators with overlapping ranges can issue equal ids; handles are then NOT recognised as foreign.
class InstanceIdAllocator {
public:
    explicit InstanceIdAllocator(uint32_t maxId = kMaxInstanceId) : first_(1), max_(maxId > kMaxInstanceId ? kMaxInstanceId : maxId) {}
    // Issues ids first..last (inclusive). An invalid range (first == 0, first > last, last > kMaxInstanceId) issues nothing.
    InstanceIdAllocator(uint32_t first, uint32_t last)
        : first_(first), max_(first == 0 || first > last || last > kMaxInstanceId ? 0 : last) {}
    InstanceId next() {
        uint32_t cur = counter_.load();
        do { if (max_ == 0 || first_ + cur > max_) return 0; } while (!counter_.compare_exchange_weak(cur, cur + 1));
        return first_ + cur;
    }
    uint32_t firstId() const { return first_; }
    uint32_t lastId() const { return max_; }
    bool owns(InstanceId id) const { return max_ != 0 && id >= first_ && id <= max_; }
private:
    std::atomic<uint32_t> counter_{0};   // how many ids this allocator has issued
    uint32_t first_, max_;
};

// Slot table owned by exactly one graphics instance. NOT thread-safe: the owner serialises access.
// A released slot's generation increases; a slot whose generation would pass maxGeneration is retired
// (never reused), so a stale handle can never alias a newer resource.
template <class Tag, class Rec>
class HandleTable {
public:
    using H = Handle<Tag>;
    explicit HandleTable(InstanceId inst, uint32_t maxGeneration = kMaxGeneration, uint32_t maxSlots = kMaxIndex + 1u)
        : inst_(inst), maxGen_(maxGeneration > kMaxGeneration ? kMaxGeneration : maxGeneration),
          maxSlots_(maxSlots > kMaxIndex + 1u ? kMaxIndex + 1u : maxSlots) {}

    InstanceId instance() const { return inst_; }

    // Returns the null handle when no slot is available.
    H allocate(Rec&& rec) {
        uint32_t idx;
        if (!free_.empty()) { idx = free_.back(); free_.pop_back(); }
        else {
            if (slots_.size() >= maxSlots_) return H();
            idx = uint32_t(slots_.size());
            slots_.emplace_back();
        }
        Slot& s = slots_[idx];
        s.rec = std::move(rec);
        s.live = true;
        ++live_;
        return H::make(idx, s.gen, inst_);
    }

    HandleCheck check(H h) const {
        if (!h.valid()) return HandleCheck::Null;
        if (h.instance() != inst_) return HandleCheck::WrongInstance;
        if (h.index() >= slots_.size()) return HandleCheck::BadIndex;
        const Slot& s = slots_[h.index()];
        if (!s.live || s.gen != h.generation()) return HandleCheck::Stale;
        return HandleCheck::Ok;
    }

    Rec*       get(H h)       { return check(h) == HandleCheck::Ok ? &slots_[h.index()].rec : nullptr; }
    const Rec* get(H h) const { return check(h) == HandleCheck::Ok ? &slots_[h.index()].rec : nullptr; }

    bool release(H h, Rec* moveOut = nullptr) {
        if (check(h) != HandleCheck::Ok) return false;
        Slot& s = slots_[h.index()];
        if (moveOut) *moveOut = std::move(s.rec);
        s.rec = Rec();
        s.live = false;
        --live_;
        if (s.gen >= maxGen_) ++retired_;          // retire: never handed out again
        else { ++s.gen; free_.push_back(h.index()); }
        return true;
    }

    // Visits live records in index order.
    template <class F> void forEach(F&& f) {
        for (uint32_t i = 0; i < slots_.size(); ++i)
            if (slots_[i].live) f(H::make(i, slots_[i].gen, inst_), slots_[i].rec);
    }

    size_t liveCount() const    { return live_; }
    size_t retiredCount() const { return retired_; }
    size_t slotCount() const    { return slots_.size(); }

private:
    struct Slot { Rec rec{}; uint32_t gen = 1; bool live = false; };
    InstanceId inst_;
    uint32_t maxGen_, maxSlots_;
    std::vector<Slot> slots_;
    std::vector<uint32_t> free_;
    size_t live_ = 0, retired_ = 0;
};

}  // namespace gfx
