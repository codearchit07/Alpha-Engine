#pragma once
// =============================================================================
// engine/ThreadSync.h  —  Lock-free synchronisation primitives
// =============================================================================
// SPSCQueue<T,N>   Single-producer / single-consumer ring buffer.
//                  Zero heap allocation.  Zero blocking.  Cache-line padded.
//                  Use: game thread → audio service thread command queue.
//
// SharedMutex      Thin wrapper around pthread_rwlock_t (available API 21+).
//                  Multiple concurrent readers, one exclusive writer.
//                  Use: game thread (write) ↔ render thread (read) on gNodes[].
// =============================================================================

#include <atomic>
#include <cstdint>
#include <cstring>
#include <pthread.h>
#include <cassert>

// ─────────────────────────────────────────────────────────────────────────────
// SPSCQueue<T, N>
//
// N must be a power of 2.  T must be trivially copyable.
// push() returns false if full (caller should handle back-pressure).
// pop()  returns false if empty.
//
// Memory order:
//   push writes tail_ with release after writing the slot.
//   pop  reads  tail_ with acquire before reading the slot.
//   This forms a happens-before edge: push data → pop data.  No mutex needed.
// ─────────────────────────────────────────────────────────────────────────────
template<typename T, size_t N>
class SPSCQueue {
    static_assert((N & (N - 1)) == 0, "SPSCQueue: N must be power of 2");
    static_assert(__is_trivially_copyable(T), "SPSCQueue: T must be trivially copyable");

    static constexpr size_t MASK = N - 1;

    // Keep head and tail on separate cache lines to avoid false sharing.
    alignas(64) std::atomic<size_t> head_{0};   // consumer reads
    alignas(64) std::atomic<size_t> tail_{0};   // producer writes
    alignas(64) T                   buf_[N];

public:
    // Producer side (game thread)
    bool push(const T& item) noexcept {
        const size_t t = tail_.load(std::memory_order_relaxed);
        const size_t next = (t + 1) & MASK;
        if (next == head_.load(std::memory_order_acquire))
            return false;   // full
        buf_[t] = item;
        tail_.store(next, std::memory_order_release);
        return true;
    }

    // Consumer side (audio service thread)
    bool pop(T& out) noexcept {
        const size_t h = head_.load(std::memory_order_relaxed);
        if (h == tail_.load(std::memory_order_acquire))
            return false;   // empty
        out = buf_[h];
        head_.store((h + 1) & MASK, std::memory_order_release);
        return true;
    }

    bool empty() const noexcept {
        return head_.load(std::memory_order_acquire) ==
               tail_.load(std::memory_order_acquire);
    }

    // Approximate count — not exact under concurrent access.
    size_t approxSize() const noexcept {
        size_t t = tail_.load(std::memory_order_relaxed);
        size_t h = head_.load(std::memory_order_relaxed);
        return (t - h) & MASK;
    }
};

// ─────────────────────────────────────────────────────────────────────────────
// SharedMutex
//
// RAII wrappers for reader (shared) and writer (exclusive) locks.
// Based on pthread_rwlock_t which is available from Android API 21.
//
// Usage:
//   SharedMutex mtx;
//   { SharedMutex::WriteGuard wg(mtx); ... }  // exclusive
//   { SharedMutex::ReadGuard  rg(mtx); ... }  // shared
// ─────────────────────────────────────────────────────────────────────────────
class SharedMutex {
public:
    SharedMutex()  { pthread_rwlock_init(&rw_, nullptr); }
    ~SharedMutex() { pthread_rwlock_destroy(&rw_); }

    SharedMutex(const SharedMutex&)            = delete;
    SharedMutex& operator=(const SharedMutex&) = delete;

    void lockRead()    { pthread_rwlock_rdlock(&rw_); }
    void unlockRead()  { pthread_rwlock_unlock(&rw_); }
    void lockWrite()   { pthread_rwlock_wrlock(&rw_); }
    void unlockWrite() { pthread_rwlock_unlock(&rw_); }

    struct ReadGuard {
        explicit ReadGuard(SharedMutex& m) : m_(m) { m_.lockRead();  }
        ~ReadGuard()                                { m_.unlockRead(); }
        ReadGuard(const ReadGuard&) = delete;
    private:
        SharedMutex& m_;
    };

    struct WriteGuard {
        explicit WriteGuard(SharedMutex& m) : m_(m) { m_.lockWrite();  }
        ~WriteGuard()                                 { m_.unlockWrite(); }
        WriteGuard(const WriteGuard&) = delete;
    private:
        SharedMutex& m_;
    };

private:
    pthread_rwlock_t rw_;
};

// ─────────────────────────────────────────────────────────────────────────────
// Semaphore
//
// Lightweight binary / counting semaphore using a condvar.
// Used to wake the render thread when the game thread has committed new state.
// ─────────────────────────────────────────────────────────────────────────────
class Semaphore {
public:
    explicit Semaphore(int initial = 0) : count_(initial) {
        pthread_mutex_init(&mtx_, nullptr);
        pthread_cond_init(&cv_,   nullptr);
    }
    ~Semaphore() {
        pthread_cond_destroy(&cv_);
        pthread_mutex_destroy(&mtx_);
    }

    void post() {
        pthread_mutex_lock(&mtx_);
        ++count_;
        pthread_cond_signal(&cv_);
        pthread_mutex_unlock(&mtx_);
    }

    // Blocks until count > 0, then decrements.
    void wait() {
        pthread_mutex_lock(&mtx_);
        while (count_ == 0) pthread_cond_wait(&cv_, &mtx_);
        --count_;
        pthread_mutex_unlock(&mtx_);
    }

    // Returns false on timeout (timeoutMs == 0 → non-blocking try).
    bool waitFor(int timeoutMs) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec  +=  timeoutMs / 1000;
        ts.tv_nsec += (timeoutMs % 1000) * 1000000LL;
        if (ts.tv_nsec >= 1000000000LL) { ts.tv_sec++; ts.tv_nsec -= 1000000000LL; }

        pthread_mutex_lock(&mtx_);
        int rc = 0;
        while (count_ == 0 && rc == 0)
            rc = pthread_cond_timedwait(&cv_, &mtx_, &ts);
        bool got = (count_ > 0);
        if (got) --count_;
        pthread_mutex_unlock(&mtx_);
        return got;
    }

private:
    pthread_mutex_t mtx_;
    pthread_cond_t  cv_;
    int             count_;
};
