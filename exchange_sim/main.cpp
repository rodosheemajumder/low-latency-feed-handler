#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "common/protocol.hpp"
#include "exchange_sim/matching_engine.hpp"

// Usage: ./exchange_sim [host] [port] [num_orders] [orders_per_sec]
int main(int argc, char** argv) {
    const char* host    = argc > 1 ? argv[1] : "127.0.0.1";
    uint16_t port       = argc > 2 ? static_cast<uint16_t>(std::atoi(argv[2])) : 9000;
    uint64_t num_orders = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 200000;
    uint64_t rate       = argc > 4 ? std::strtoull(argv[4], nullptr, 10) : 50000;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);   // SOCK_DGRAM = UDP
    if (fd < 0) { perror("socket"); return 1; }

    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &dest.sin_addr) != 1) { std::fprintf(stderr, "bad host\n"); return 1; }

    MatchingEngine engine;
    std::mt19937_64 rng(42);               // fixed seed: the same random orders every run
    std::vector<uint64_t> placed_ids;      // orders we may cancel later
    std::vector<Event> events;
    uint64_t seq = 1;
    uint64_t sent = 0;

    const uint64_t interval_ns = 1000000000ull / rate;
    uint64_t next_send = now_ns();

    for (uint64_t i = 0; i < num_orders; ++i) {
        events.clear();

        if (!placed_ids.empty() && rng() % 100 < 20) {          // 20%: cancel an old order
            size_t idx = rng() % placed_ids.size();
            uint64_t id = placed_ids[idx];
            placed_ids[idx] = placed_ids.back();
            placed_ids.pop_back();
            engine.cancel(id, events);
        } else {                                                 // 80%: new order near 100.00
            Side side = (rng() & 1) ? Side::Buy : Side::Sell;
            int64_t price = 10000 + static_cast<int64_t>(rng() % 21) - 10;
            uint32_t qty = 1 + static_cast<uint32_t>(rng() % 100);
            placed_ids.push_back(engine.submit_limit(side, price, qty, events));
        }

        for (const Event& e : events) {                          // one packet per event
            MdMessage m{};
            m.seq = seq++;
            m.order_id = e.order_id;
            m.price = e.price;
            m.qty = e.qty;
            m.type = e.type;
            m.side = e.side;
            m.send_ts_ns = now_ns();                             // stamp the time just before sending
            sendto(fd, &m, sizeof m, 0, reinterpret_cast<sockaddr*>(&dest), sizeof dest);
            ++sent;
        }

        next_send += interval_ns;                                // wait to keep the chosen speed
        while (now_ns() < next_send) {}
    }

    std::printf("exchange_sim: %llu orders -> %llu messages sent, %zu orders still resting\n",
                static_cast<unsigned long long>(num_orders),
                static_cast<unsigned long long>(sent), engine.open_orders());
    close(fd);
    return 0;
}