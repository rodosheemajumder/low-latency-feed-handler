// Compares the lock-free SPSC queue with the mutex queue.
//   1) throughput: producer pushes as fast as it can
//   2) latency:    producer pushes at a fixed rate; we measure push -> pop time per item
//
// Usage: ./queue_bench [capacity=65536] [throughput_items=5000000] [latency_items=500000] [latency_rate=500000]
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#include "common/protocol.hpp"   // for now_ns()
#include "lib/mutex_queue.hpp"
#include "lib/spsc_queue.hpp"

struct Item {
    uint64_t seq;
    uint64_t push_ts;
};

template <typename Q>
static double throughput_run(size_t cap, uint64_t n, uint64_t& errors) {
    Q q(cap);
    std::atomic<bool> go{false};
    uint64_t t0 = 0, t1 = 0;
    errors = 0;

    std::thread producer([&] {
        while (!go.load(std::memory_order_acquire)) {}
        for (uint64_t i = 0; i < n; ++i) {
            Item it{i, 0};
            while (!q.try_push(it)) {}
        }
    });
    std::thread consumer([&] {
        while (!go.load(std::memory_order_acquire)) {}
        Item it;
        uint64_t expected = 0;
        while (expected < n) {
            if (q.try_pop(it)) {
                if (it.seq != expected) ++errors;     // items must arrive in order
                ++expected;
            }
        }
        t1 = now_ns();
    });

    t0 = now_ns();
    go.store(true, std::memory_order_release);
    producer.join();
    consumer.join();
    return static_cast<double>(n) / (static_cast<double>(t1 - t0) / 1e9) / 1e6;   // million items/sec
}

template <typename Q>
static std::vector<uint64_t> latency_run(size_t cap, uint64_t n, uint64_t rate) {
    Q q(cap);
    std::vector<uint64_t> lat(n);
    std::atomic<bool> go{false};
    const uint64_t interval = 1000000000ull / rate;

    std::thread producer([&] {
        while (!go.load(std::memory_order_acquire)) {}
        uint64_t next = now_ns();
        for (uint64_t i = 0; i < n; ++i) {
            next += interval;
            while (now_ns() < next) {}                    // wait for our slot (fixed rate)
            Item it{i, now_ns()};
            while (!q.try_push(it)) it.push_ts = now_ns();
        }
    });
    std::thread consumer([&] {
        while (!go.load(std::memory_order_acquire)) {}
        Item it;
        uint64_t got = 0;
        while (got < n) {
            if (q.try_pop(it)) { lat[it.seq] = now_ns() - it.push_ts; ++got; }
        }
    });

    go.store(true, std::memory_order_release);
    producer.join();
    consumer.join();
    return lat;
}

static uint64_t pct(const std::vector<uint64_t>& sorted, double p) {
    size_t k = static_cast<size_t>(p / 100.0 * static_cast<double>(sorted.size() - 1) + 0.5);
    return sorted[std::min(k, sorted.size() - 1)];
}

template <typename Q>
static void bench(const char* name, size_t cap, uint64_t tp_n, uint64_t lat_n, uint64_t rate) {
    uint64_t errors = 0, warm_errors = 0;
    throughput_run<Q>(cap, tp_n / 10, warm_errors);       // warm-up run (result ignored)
    double mops = throughput_run<Q>(cap, tp_n, errors);

    std::vector<uint64_t> lat = latency_run<Q>(cap, lat_n, rate);
    std::sort(lat.begin(), lat.end());

    std::printf("%-12s %10.2f %12llu %8llu %8llu %10llu   order_errors=%llu\n", name, mops,
                (unsigned long long)pct(lat, 50), (unsigned long long)pct(lat, 99),
                (unsigned long long)pct(lat, 99.9), (unsigned long long)lat.back(),
                (unsigned long long)errors);
}

int main(int argc, char** argv) {
    size_t cap      = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 65536;
    uint64_t tp_n   = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 5000000;
    uint64_t lat_n  = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 500000;
    uint64_t rate   = argc > 4 ? std::strtoull(argv[4], nullptr, 10) : 500000;

    std::printf("capacity=%zu  throughput_items=%llu  latency: %llu items at %llu/sec\n", cap,
                (unsigned long long)tp_n, (unsigned long long)lat_n, (unsigned long long)rate);
    std::printf("%-12s %10s %12s %8s %8s %10s\n", "queue", "M items/s", "p50 (ns)", "p99", "p99.9", "max");
    bench<MutexQueue<Item>>("mutex", cap, tp_n, lat_n, rate);
    bench<SpscQueue<Item>>("lock-free", cap, tp_n, lat_n, rate);
    return 0;
}