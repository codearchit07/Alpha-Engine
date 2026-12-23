#ifndef U_MEMORY_H
#define U_MEMORY_H

#include "u_syscall.h"

namespace u {

constexpr uword U_WORD_SIZE = sizeof(uword);
constexpr uword U_WORD_MASK = U_WORD_SIZE - 1;

inline void* memset(void* dst, i32 value, usize n) {
    u8* d = (u8*)dst;
    u8 v = (u8)value;

    while (n && ((usize)d & U_WORD_MASK)) {
        *d++ = v;
        n--;
    }

    if (n >= U_WORD_SIZE) {
        uword pattern = v;
        for (usize shift = 8; shift < U_WORD_SIZE * 8; shift <<= 1) {
            pattern |= pattern << shift;
        }
        uword* dw = (uword*)d;
        usize words = n / U_WORD_SIZE;
        for (usize i = 0; i < words; ++i) dw[i] = pattern;
        d += words * U_WORD_SIZE;
        n -= words * U_WORD_SIZE;
    }

    while (n--) *d++ = v;
    return dst;
}

inline void* memcpy(void* dst, const void* src, usize n) {
    u8* d = (u8*)dst;
    const u8* s = (const u8*)src;

    if ((((usize)d ^ (usize)s) & U_WORD_MASK) == 0) {
        while (n && ((usize)d & U_WORD_MASK)) {
            *d++ = *s++;
            n--;
        }
        uword* dw = (uword*)d;
        const uword* sw = (const uword*)s;
        usize words = n / U_WORD_SIZE;
        for (usize i = 0; i < words; ++i) dw[i] = sw[i];
        d += words * U_WORD_SIZE;
        s += words * U_WORD_SIZE;
        n -= words * U_WORD_SIZE;
    }

    while (n--) *d++ = *s++;
    return dst;
}

inline void* memmove(void* dst, const void* src, usize n) {
    u8* d = (u8*)dst;
    const u8* s = (const u8*)src;

    if (d == s || n == 0) return dst;

    if (d < s || d >= s + n) return memcpy(dst, src, n);

    d += n;
    s += n;
    while (n--) *--d = *--s;
    return dst;
}

inline i32 memcmp(const void* a, const void* b, usize n) {
    const u8* pa = (const u8*)a;
    const u8* pb = (const u8*)b;

    while (n >= U_WORD_SIZE) {
        uword wa, wb;
        memcpy(&wa, pa, U_WORD_SIZE);
        memcpy(&wb, pb, U_WORD_SIZE);
        if (wa != wb) break;
        pa += U_WORD_SIZE;
        pb += U_WORD_SIZE;
        n -= U_WORD_SIZE;
    }

    while (n--) {
        if (*pa != *pb) return (i32)*pa - (i32)*pb;
        pa++; pb++;
    }
    return 0;
}

inline void* memchr(const void* s, i32 c, usize n) {
    const u8* p = (const u8*)s;
    u8 v = (u8)c;
    for (usize i = 0; i < n; ++i) {
        if (p[i] == v) return (void*)(p + i);
    }
    return nullptr;
}

inline void memswap(void* a, void* b, usize n) {
    u8* pa = (u8*)a;
    u8* pb = (u8*)b;
    while (n >= U_WORD_SIZE) {
        uword ta, tb;
        memcpy(&ta, pa, U_WORD_SIZE);
        memcpy(&tb, pb, U_WORD_SIZE);
        memcpy(pa, &tb, U_WORD_SIZE);
        memcpy(pb, &ta, U_WORD_SIZE);
        pa += U_WORD_SIZE; pb += U_WORD_SIZE; n -= U_WORD_SIZE;
    }
    while (n--) {
        u8 t = *pa;
        *pa = *pb;
        *pb = t;
        pa++; pb++;
    }
}

inline void memzero_volatile(void* dst, usize n) {
    volatile u8* d = (volatile u8*)dst;
    for (usize i = 0; i < n; ++i) d[i] = 0;
}

}

#endif

