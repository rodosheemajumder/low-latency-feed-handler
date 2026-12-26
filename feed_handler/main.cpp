// feed_handler: receives UDP market data, keeps an order book, measures latency.
//
// Usage: ./feed_handler [port=9000] [out_csv=latency.csv] [mode=direct]
//   mode direct : one thread receives AND updates the book (original behaviour)
//   mode mutex  : receiver thread -> mutex queue    -> book thread
//   mode spsc   : receiver thread -> lock-free queue -> book thread
// Start this FIRST, then start exchange_sim. It exits ~2 seconds after the data stops.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#include "common/protocol.hpp"
#include "feed_handler/order_book.hpp"
#include "lib/mutex_queue.hpp"
#include "lib/spsc_queue.hpp"

struct Sample {
    uint64_t seq;
    uint64_t net_ns;    // send -> received by the receiver thread
    uint64_t total_ns;  // send -> book updated (includes time spent in the queue, if any)
};

struct Item {           // what travels through the queue
    MdMessage msg;
    uint64_t recv_ns;
};

struct Stats {
    uint64_t received = 0, lost = 0, out_of_order = 0, bad_size = 0, queue_full = 0;
};

static void add_sample(std::vector<Sample>& samples, const MdMessage& m, uint64_t recv_ns, uint64_t done_ns) {
    if (samples.size() < samples.capacity()) {          // never grow (= never allocate) while running
        samples.push_back({m.seq,
                           recv_ns > m.send_ts_ns ? recv_ns - m.send_ts_ns : 0,
                           done_ns > m.send_ts_ns ? done_ns - m.send_ts_ns : 0});
    }
}

// Receives packets until 2 seconds of silence. For every good packet calls on_packet(msg, recv_ns).
template <typename F>
static void receive_loop(int fd, Stats& st, F&& on_packet) {
    uint64_t expected_seq = 0;
    while (true) {
        MdMessage msg;
        ssize_t n = recvfrom(fd, &msg, sizeof msg, 0, nullptr, nullptr);
        uint64_t recv_ns = now_ns();                    // timestamp as early as possible

        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (st.received > 0) break;             // data stopped => finish
                continue;                               // still waiting for the first packet
            }
            perror("recvfrom");
            break;
        }
        if (static_cast<size_t>(n) != sizeof msg) { ++st.bad_size; continue; }

        // sequence-number gap detection
        if (expected_seq == 0) expected_seq = msg.seq;
        if (msg.seq == expected_seq)      expected_seq = msg.seq + 1;
        else if (msg.seq > expected_seq)  { st.lost += msg.seq - expected_seq; expected_seq = msg.seq + 1; }
        else                              ++st.out_of_order;

        ++st.received;
        on_packet(msg, recv_ns);
    }
}

// Receiver thread (this one) pushes into the queue; a second thread pops and updates the book.
template <typename Queue>
static void run_queued(int fd, Stats& st, std::vector<Sample>& samples, OrderBook& book, uint64_t& unknown) {
    Queue q(1 << 16);
    std::atomic<bool> done{false};

    std::thread book_thread([&] {
        Item it;
        auto process = [&](const Item& x) {
            if (!book.on_message(x.msg)) ++unknown;
            add_sample(samples, x.msg, x.recv_ns, now_ns());
        };
        while (true) {
            if (q.try_pop(it)) { process(it); continue; }
            if (done.load(std::memory_order_acquire)) {     // receiver finished: drain what is left
                while (q.try_pop(it)) process(it);
                break;
            }
        }
    });

    receive_loop(fd, st, [&](const MdMessage& m, uint64_t recv_ns) {
        Item it{m, recv_ns};
        bool was_full = false;
        while (!q.try_push(it)) was_full = true;            // queue full: wait for the book thread
        if (was_full) ++st.queue_full;
    });

    done.store(true, std::memory_order_release);
    book_thread.join();
}

int main(int argc, char** argv) {
    uint16_t port       = argc > 1 ? static_cast<uint16_t>(std::atoi(argv[1])) : 9000;
    const char* out_csv = argc > 2 ? argv[2] : "latency.csv";
    const char* mode    = argc > 3 ? argv[3] : "direct";

    bool is_direct = std::strcmp(mode, "direct") == 0;
    bool is_mutex  = std::strcmp(mode, "mutex") == 0;
    bool is_spsc   = std::strcmp(mode, "spsc") == 0;
    if (!is_direct && !is_mutex && !is_spsc) {
        std::fprintf(stderr, "mode must be direct, mutex or spsc\n");
        return 1;
    }

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { perror("socket"); return 1; }

    int rcvbuf = 4 * 1024 * 1024;                       // bigger kernel buffer => fewer drops
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof rcvbuf);
    timeval tv{2, 0};                                   // recvfrom gives up after 2s of silence
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) < 0) { perror("bind"); return 1; }

    std::vector<Sample> samples;
    samples.reserve(2000000);                           // allocate ONCE, so the hot loop never mallocs

    OrderBook book;
    Stats st;
    uint64_t unknown_order = 0;

    std::printf("feed_handler: mode=%s, listening on UDP port %u ...\n", mode, port);

    if (is_direct) {
        receive_loop(fd, st, [&](const MdMessage& m, uint64_t recv_ns) {
            if (!book.on_message(m)) ++unknown_order;
            add_sample(samples, m, recv_ns, now_ns());
        });
    } else if (is_mutex) {
        run_queued<MutexQueue<Item>>(fd, st, samples, book, unknown_order);
    } else {
        run_queued<SpscQueue<Item>>(fd, st, samples, book, unknown_order);
    }

    if (FILE* f = std::fopen(out_csv, "w")) {
        std::fprintf(f, "seq,net_ns,total_ns\n");
        for (const Sample& s : samples)
            std::fprintf(f, "%llu,%llu,%llu\n", static_cast<unsigned long long>(s.seq),
                         static_cast<unsigned long long>(s.net_ns),
                         static_cast<unsigned long long>(s.total_ns));
        std::fclose(f);
    }

    std::printf("mode=%s received=%llu lost=%llu out_of_order=%llu unknown_order=%llu bad_size=%llu queue_full=%llu\n",
                mode, (unsigned long long)st.received, (unsigned long long)st.lost,
                (unsigned long long)st.out_of_order, (unsigned long long)unknown_order,
                (unsigned long long)st.bad_size, (unsigned long long)st.queue_full);
    auto bb = book.best_bid();
    auto ba = book.best_ask();
    if (bb) std::printf("best bid: %lld x %llu\n", (long long)bb->first, (unsigned long long)bb->second);
    if (ba) std::printf("best ask: %lld x %llu\n", (long long)ba->first, (unsigned long long)ba->second);
    std::printf("open orders in book: %zu\nlatency samples written to %s\n", book.open_orders(), out_csv);
    close(fd);
    return 0;
}