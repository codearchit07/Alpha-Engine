#pragma once

#ifndef U_GLOBAL_NEW_H
#define U_GLOBAL_NEW_H

#include "u_allocator.h"

#include <new>
#include <cstddef>

void* operator new(std::size_t size) {
    if (void* p = u::u_malloc((u::usize)size))
        return p;

    throw std::bad_alloc();
}

void* operator new[](std::size_t size) {
    if (void* p = u::u_malloc((u::usize)size))
        return p;

    throw std::bad_alloc();
}

void operator delete(void* ptr) noexcept {
    u::u_free(ptr);
}

void operator delete[](void* ptr) noexcept {
    u::u_free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
    u::u_free(ptr);
}

void operator delete[](void* ptr, std::size_t) noexcept {
    u::u_free(ptr);
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    return u::u_malloc((u::usize)size);
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    return u::u_malloc((u::usize)size);
}

void operator delete(void* ptr, const std::nothrow_t&) noexcept {
    u::u_free(ptr);
}

void operator delete[](void* ptr, const std::nothrow_t&) noexcept {
    u::u_free(ptr);
}

void operator delete(void* ptr, std::size_t,
                     const std::nothrow_t&) noexcept {
    u::u_free(ptr);
}

void operator delete[](void* ptr, std::size_t,
                       const std::nothrow_t&) noexcept {
    u::u_free(ptr);
}

#endif
