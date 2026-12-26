#pragma once
// Lock-free single-producer / single-consumer (SPSC) ring buffer.
// Exactly ONE thread may call try_push and exactly ONE other thread may call try_pop.
#include <atomic>
#include <cassert>
#include <cstddef>
#include <vector>

// Keep head_ and tail_ on different cache lines (avoids "false sharing").
// 128 covers Apple M-series chips; Intel/AMD use 64.
constexpr size_t kCacheLine = 128;

template <typename T>
class SpscQueue {
public:
    // capacity must be a power of two (so we can use & instead of % to wrap around)
    explicit SpscQueue(size_t capacity) : mask_(capacity - 1), buf_(capacity) {
        assert(capacity >= 2 && (capacity & (capacity - 1)) == 0);
    }

    // Called only by the producer thread. Returns false if the queue is full.
    bool try_push(const T& v) {
        const size_t t = tail_.load(std::memory_order_relaxed);        // my own index
        if (t - head_.load(std::memory_order_acquire) == buf_.size())  // see consumer's progress
            return false;
        buf_[t & mask_] = v;                                           // 1) write the data
        tail_.store(t + 1, std::memory_order_release);                 // 2) then publish it
        return true;
    }

    // Called only by the consumer thread. Returns false if the queue is empty.
    bool try_pop(T& out) {
        const size_t h = head_.load(std::memory_order_relaxed);        // my own index
        if (h == tail_.load(std::memory_order_acquire))                // see producer's progress
            return false;
        out = buf_[h & mask_];                                         // 1) read the data
        head_.store(h + 1, std::memory_order_release);                 // 2) then free the slot
        return true;
    }

private:
    const size_t mask_;
    std::vector<T> buf_;
    alignas(kCacheLine) std::atomic<size_t> head_{0};  // next slot to read  (written by consumer)
    alignas(kCacheLine) std::atomic<size_t> tail_{0};  // next slot to write (written by producer)
};