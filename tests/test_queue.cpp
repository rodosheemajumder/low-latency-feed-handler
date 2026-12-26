// Correctness tests for both queues.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "lib/mutex_queue.hpp"
#include "lib/spsc_queue.hpp"

// Like assert, but always active.
#define CHECK(x)                                                              \
    do {                                                                      \
        if (!(x)) {                                                           \
            std::fprintf(stderr, "CHECK failed: %s (line %d)\n", #x, __LINE__); \
            std::abort();                                                     \
        }                                                                     \
    } while (0)

template <typename Q>
static void single_thread_test() {
    Q q(8);
    uint64_t v = 0;
    CHECK(!q.try_pop(v));                          // empty at the start
    for (uint64_t i = 0; i < 8; ++i) CHECK(q.try_push(i));
    CHECK(!q.try_push(99));                        // full: 9th push is refused
    for (uint64_t i = 0; i < 8; ++i) { CHECK(q.try_pop(v)); CHECK(v == i); }   // FIFO order
    CHECK(!q.try_pop(v));
    for (uint64_t i = 0; i < 100; ++i) {           // wrap around the ring many times
        CHECK(q.try_push(i));
        CHECK(q.try_pop(v));
        CHECK(v == i);
    }
}

// One thread pushes 0..N-1, another pops. Every item must arrive exactly once, in order.
template <typename Q>
static void two_thread_test() {
    const uint64_t N = 2000000;
    Q q(1024);
    std::thread producer([&] {
        for (uint64_t i = 0; i < N; ++i)
            while (!q.try_push(i)) {}
    });
    uint64_t expected = 0, v = 0;
    while (expected < N) {
        if (q.try_pop(v)) { CHECK(v == expected); ++expected; }
    }
    producer.join();
    CHECK(!q.try_pop(v));
}

int main() {
    single_thread_test<SpscQueue<uint64_t>>();
    single_thread_test<MutexQueue<uint64_t>>();
    two_thread_test<SpscQueue<uint64_t>>();
    two_thread_test<MutexQueue<uint64_t>>();
    std::puts("all queue tests passed");
    return 0;
}
