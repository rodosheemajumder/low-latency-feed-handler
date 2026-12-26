#pragma once
// Same interface and same fixed capacity as SpscQueue, but protected by a std::mutex.
// Used as the baseline to compare against the lock-free queue.
#include <cstddef>
#include <mutex>
#include <vector>

template <typename T>
class MutexQueue {
public:
    explicit MutexQueue(size_t capacity) : buf_(capacity) {}

    bool try_push(const T& v) {
        std::lock_guard<std::mutex> lock(m_);
        if (count_ == buf_.size()) return false;
        buf_[(head_ + count_) % buf_.size()] = v;
        ++count_;
        return true;
    }

    bool try_pop(T& out) {
        std::lock_guard<std::mutex> lock(m_);
        if (count_ == 0) return false;
        out = buf_[head_];
        head_ = (head_ + 1) % buf_.size();
        --count_;
        return true;
    }

private:
    std::mutex m_;
    std::vector<T> buf_;
    size_t head_ = 0;
    size_t count_ = 0;
};