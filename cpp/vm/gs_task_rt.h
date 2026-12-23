// gs_task_rt.h -- the native threading runtime shared by the G# VM and the AOT backend.
//
// Plain C++17. It knows nothing about G# values: backends put their own payloads inside the std::function jobs.
//
// Model: ISOLATES. Every OS thread that runs G# code owns a private heap/GC (a RegInterp in the VM). Nothing is
// shared between isolates, so there is no global lock and no data race on G# objects. Values cross a thread
// boundary only by deep copy (a "packet", built by the backend). Each isolate has an Inbox: the only way another
// thread can hand work back to it. Task continuations, async resumptions and Task completions all run on the
// isolate's own thread, when it pumps its Inbox.
//
//   ThreadPool  bounded set of OS worker threads + bounded job queue (jobs are opaque std::function<void()>)
//   Inbox       thread-safe queue of jobs addressed to one isolate; the owner pumps it and may sleep on it
//   flags       process-wide atomic booleans: the cancellation state shared by every copy of a CancellationToken
#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gsrt {

using Job   = std::function<void()>;
using Clock = std::chrono::steady_clock;

// ---------------------------------------------------------------------------------------------------------------
// ThreadPool: `workers` OS threads (started lazily on the first submit) draining one bounded FIFO queue.
// ---------------------------------------------------------------------------------------------------------------
class ThreadPool {
public:
    explicit ThreadPool(size_t workers, size_t maxQueue = 4096) : workers_(workers ? workers : 1), maxQueue_(maxQueue) {}
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    ~ThreadPool() { shutdown(); }

    // false when the pool is shut down or the queue is full (the caller reports the error; nothing blocks)
    bool trySubmit(Job j) {
        {
            std::lock_guard<std::mutex> lk(m_);
            if (stopping_ || queue_.size() >= maxQueue_) return false;
            if (threads_.empty()) startLocked();
            queue_.push_back(std::move(j));
        }
        cv_.notify_one();
        return true;
    }

    // Stops accepting work, lets the workers finish everything already queued, joins them. Idempotent.
    void shutdown() {
        std::vector<std::thread> ts;
        {
            std::lock_guard<std::mutex> lk(m_);
            if (stopping_ && threads_.empty()) return;
            stopping_ = true;
            ts.swap(threads_);
        }
        cv_.notify_all();
        for (auto& t : ts) if (t.joinable()) t.join();
    }

    size_t workerCount() const { return workers_; }
    size_t queued() const { std::lock_guard<std::mutex> lk(m_); return queue_.size(); }
    size_t running() const { return running_.load(); }

private:
    void startLocked() {
        for (size_t i = 0; i < workers_; ++i) threads_.emplace_back([this] { loop(); });
    }
    void loop() {
        for (;;) {
            Job j;
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [&] { return stopping_ || !queue_.empty(); });
                if (queue_.empty()) return;            // stopping and drained
                j = std::move(queue_.front());
                queue_.pop_front();
            }
            ++running_;
            try { j(); } catch (...) {}                // a job must never take the worker down
            --running_;
        }
    }

    const size_t            workers_, maxQueue_;
    mutable std::mutex      m_;
    std::condition_variable cv_;
    std::deque<Job>         queue_;
    std::vector<std::thread> threads_;
    std::atomic<size_t>     running_{0};
    bool                    stopping_{false};
};

// Worker count: GS_THREADS if set (1..64), otherwise hardware threads - 1 clamped to [2, 16].
inline size_t defaultWorkerCount() {
    if (const char* e = std::getenv("GS_THREADS")) {
        long n = std::strtol(e, nullptr, 10);
        if (n >= 1 && n <= 64) return (size_t)n;
    }
    unsigned hw = std::thread::hardware_concurrency();
    size_t n = hw > 1 ? hw - 1 : 1;
    if (n < 2) n = 2;
    if (n > 16) n = 16;
    return n;
}

// The process-wide pool. Never destroyed before main() returns (see poolShutdown()).
inline ThreadPool& pool() {
    static ThreadPool* p = new ThreadPool(defaultWorkerCount());
    return *p;
}
inline void poolShutdown() { pool().shutdown(); }

// ---------------------------------------------------------------------------------------------------------------
// Inbox: jobs addressed to one isolate. Any thread may post; only the owner pops/waits.
// `outstanding` counts work the isolate has handed to the pool whose completion will still be posted back, so the
// owner's run loop knows it is not idle yet even while its Inbox is momentarily empty.
// ---------------------------------------------------------------------------------------------------------------
class Inbox {
public:
    void post(Job j) {
        {
            std::lock_guard<std::mutex> lk(m_);
            q_.push_back(std::move(j));
        }
        cv_.notify_one();
    }
    // owner thread: take one job if available
    bool tryPop(Job& out) {
        std::lock_guard<std::mutex> lk(m_);
        if (q_.empty()) return false;
        out = std::move(q_.front());
        q_.pop_front();
        return true;
    }
    // owner thread: sleep until a job is posted or `maxWait` elapses; true if a job is waiting
    bool wait(std::chrono::milliseconds maxWait) {
        std::unique_lock<std::mutex> lk(m_);
        if (!q_.empty()) return true;
        cv_.wait_for(lk, maxWait, [&] { return !q_.empty(); });
        return !q_.empty();
    }
    bool empty() const { std::lock_guard<std::mutex> lk(m_); return q_.empty(); }

    void addOutstanding(int d) { outstanding_ += d; }
    int  outstanding() const { return outstanding_.load(); }

private:
    mutable std::mutex      m_;
    std::condition_variable cv_;
    std::deque<Job>         q_;
    std::atomic<int>        outstanding_{0};
};

// ---------------------------------------------------------------------------------------------------------------
// Cancellation flags: shared by every isolate's copy of one CancellationToken.
// ---------------------------------------------------------------------------------------------------------------
class FlagTable {
public:
    int64_t create() {
        std::lock_guard<std::mutex> lk(m_);
        flags_.emplace_back(new std::atomic<bool>(false));
        return (int64_t)flags_.size();               // ids start at 1; 0 means "no token"
    }
    void set(int64_t id) { if (auto* f = at(id)) f->store(true, std::memory_order_release); }
    bool get(int64_t id) { auto* f = at(id); return f && f->load(std::memory_order_acquire); }
private:
    std::atomic<bool>* at(int64_t id) {
        std::lock_guard<std::mutex> lk(m_);
        if (id < 1 || (size_t)id > flags_.size()) return nullptr;
        return flags_[(size_t)id - 1];
    }
    std::mutex m_;
    std::vector<std::atomic<bool>*> flags_;          // intentionally never freed: a flag is 1 byte, tokens are few
};
inline FlagTable& flags() { static FlagTable* t = new FlagTable(); return *t; }

} // namespace gsrt
