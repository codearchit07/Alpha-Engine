#pragma once

#include "gs_types.h"
#include "runtime/u_allocator.h"

enum : uint8_t { GSDICT_EMPTY = 0, GSDICT_OCCUPIED = 1, GSDICT_TOMBSTONE = 2 };

struct DictEntry {
    uint64_t hash{0};
    Value key;
    Value value;
    uint8_t state{GSDICT_EMPTY};
};

struct GSDict {
    DictEntry* entries{nullptr};
    uint32_t size{0};
    uint32_t tombstones{0};
    uint32_t capacity{0};
};

inline uint64_t gsdictMixHash(uint64_t h) {
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdULL;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ULL;
    h ^= h >> 33;
    return h;
}

inline void gsdictAllocate(GSDict& dict, uint32_t capacity) {
    dict.entries = (DictEntry*)u::u_malloc(sizeof(DictEntry) * (size_t)capacity);
    for (uint32_t i = 0; i < capacity; ++i) new (&dict.entries[i]) DictEntry();
    dict.capacity = capacity;
    dict.size = 0;
    dict.tombstones = 0;
}

inline void gsdictFree(GSDict& dict) {
    if (dict.entries) {
        for (uint32_t i = 0; i < dict.capacity; ++i) dict.entries[i].~DictEntry();
        u::u_free(dict.entries);
    }
    dict.entries = nullptr;
    dict.size = 0;
    dict.tombstones = 0;
    dict.capacity = 0;
}

inline void gsdictRehash(GSDict& dict, uint32_t newCapacity) {
    GSDict fresh;
    gsdictAllocate(fresh, newCapacity);
    uint32_t mask = newCapacity - 1;
    for (uint32_t i = 0; i < dict.capacity; ++i) {
        DictEntry& e = dict.entries[i];
        if (e.state != GSDICT_OCCUPIED) continue;
        uint32_t idx = (uint32_t)(e.hash & mask);
        while (fresh.entries[idx].state == GSDICT_OCCUPIED) idx = (idx + 1) & mask;
        fresh.entries[idx].hash = e.hash;
        fresh.entries[idx].key = e.key;
        fresh.entries[idx].value = e.value;
        fresh.entries[idx].state = GSDICT_OCCUPIED;
    }
    fresh.size = dict.size;
    gsdictFree(dict);
    dict = fresh;
}

inline void gsdictMaybeGrow(GSDict& dict) {
    if (dict.capacity == 0) { gsdictAllocate(dict, 16); return; }
    if ((uint64_t)dict.size + dict.tombstones + 1 <= ((uint64_t)dict.capacity * 3) / 4) return;
    uint32_t newCap = dict.capacity;
    while ((uint64_t)dict.size + 1 > ((uint64_t)newCap * 3) / 4) newCap *= 2;
    gsdictRehash(dict, newCap);
}

template <class HashFn, class EqFn>
Value* gsdictFind(GSDict& dict, const Value& key, HashFn&& hashOf, EqFn&& eq) {
    if (dict.capacity == 0) return nullptr;
    uint64_t hash = gsdictMixHash((uint64_t)(uint32_t)hashOf(key));
    uint32_t mask = dict.capacity - 1;
    uint32_t index = (uint32_t)(hash & mask);
    for (;;) {
        DictEntry& e = dict.entries[index];
        if (e.state == GSDICT_EMPTY) return nullptr;
        if (e.state == GSDICT_OCCUPIED && e.hash == hash && eq(e.key, key)) return &e.value;
        index = (index + 1) & mask;
    }
}

template <class HashFn, class EqFn>
bool gsdictSet(GSDict& dict, const Value& key, const Value& value, HashFn&& hashOf, EqFn&& eq) {
    gsdictMaybeGrow(dict);
    uint64_t hash = gsdictMixHash((uint64_t)(uint32_t)hashOf(key));
    uint32_t mask = dict.capacity - 1;
    uint32_t index = (uint32_t)(hash & mask);
    int64_t firstTombstone = -1;
    for (uint32_t probes = 0; probes < dict.capacity; ++probes) {
        DictEntry& e = dict.entries[index];
        if (e.state == GSDICT_OCCUPIED) {
            if (e.hash == hash && eq(e.key, key)) { e.value = value; return false; }
        } else if (e.state == GSDICT_TOMBSTONE) {
            if (firstTombstone < 0) firstTombstone = index;
        } else {
            uint32_t at = (firstTombstone >= 0) ? (uint32_t)firstTombstone : index;
            DictEntry& slot = dict.entries[at];
            slot.hash = hash; slot.key = key; slot.value = value; slot.state = GSDICT_OCCUPIED;
            if (firstTombstone >= 0) dict.tombstones--;
            dict.size++;
            return true;
        }
        index = (index + 1) & mask;
    }
    return false;
}

template <class HashFn, class EqFn>
bool gsdictRemove(GSDict& dict, const Value& key, HashFn&& hashOf, EqFn&& eq) {
    if (dict.capacity == 0) return false;
    uint64_t hash = gsdictMixHash((uint64_t)(uint32_t)hashOf(key));
    uint32_t mask = dict.capacity - 1;
    uint32_t index = (uint32_t)(hash & mask);
    for (uint32_t probes = 0; probes < dict.capacity; ++probes) {
        DictEntry& e = dict.entries[index];
        if (e.state == GSDICT_EMPTY) return false;
        if (e.state == GSDICT_OCCUPIED && e.hash == hash && eq(e.key, key)) {
            e.state = GSDICT_TOMBSTONE;
            e.key = Value::null_v();
            e.value = Value::null_v();
            dict.size--;
            dict.tombstones++;
            return true;
        }
        index = (index + 1) & mask;
    }
    return false;
}

