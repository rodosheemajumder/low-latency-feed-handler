#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "common/protocol.hpp"
#include "feed_handler/order_book.hpp"

struct Sample {
    uint64_t seq;
    uint64_t net_ns;    // time from sending to receiving
    uint64_t total_ns;  // time from sending to receiving AND updating the book
};

// Usage: ./feed_handler [port] [out_csv]    (start this BEFORE exchange_sim)
int main(int argc, char** argv) {
    uint16_t port       = argc > 1 ? static_cast<uint16_t>(std::atoi(argv[1])) : 9000;
    const char* out_csv = argc > 2 ? argv[2] : "latency.csv";

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { perror("socket"); return 1; }

    int rcvbuf = 4 * 1024 * 1024;                       // bigger waiting room for packets
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof rcvbuf);
    timeval tv{2, 0};                                   // stop waiting after 2 seconds of silence
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) < 0) { perror("bind"); return 1; }

    std::vector<Sample> samples;
    samples.reserve(2000000);                           // reserve memory once, up front

    OrderBook book;
    uint64_t received = 0, lost = 0, out_of_order = 0, unknown_order = 0, bad_size = 0;
    uint64_t expected_seq = 0;

    std::printf("feed_handler: listening on UDP port %u ...\n", port);

    while (true) {
        MdMessage msg;
        ssize_t n = recvfrom(fd, &msg, sizeof msg, 0, nullptr, nullptr);
        uint64_t recv_ns = now_ns();                    // note the time as soon as it arrives

        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                if (received > 0) break;                // data stopped, so we are done
                continue;                               // no data yet, keep waiting
            }
            perror("recvfrom");
            break;
        }
        if (static_cast<size_t>(n) != sizeof msg) { ++bad_size; continue; }

        // Did we skip a packet number? Then packets were lost.
        if (expected_seq == 0) expected_seq = msg.seq;
        if (msg.seq == expected_seq)      expected_seq = msg.seq + 1;
        else if (msg.seq > expected_seq)  { lost += msg.seq - expected_seq; expected_seq = msg.seq + 1; }
        else                              ++out_of_order;

        if (!book.on_message(msg)) ++unknown_order;     // update the order book

        uint64_t done_ns = now_ns();
        ++received;

        if (samples.size() < samples.capacity()) {      // never grow the vector while running
            samples.push_back({msg.seq,
                               recv_ns > msg.send_ts_ns ? recv_ns - msg.send_ts_ns : 0,
                               done_ns > msg.send_ts_ns ? done_ns - msg.send_ts_ns : 0});
        }
    }

    if (FILE* f = std::fopen(out_csv, "w")) {
        std::fprintf(f, "seq,net_ns,total_ns\n");
        for (const Sample& s : samples)
            std::fprintf(f, "%llu,%llu,%llu\n", static_cast<unsigned long long>(s.seq),
                         static_cast<unsigned long long>(s.net_ns),
                         static_cast<unsigned long long>(s.total_ns));
        std::fclose(f);
    }

    std::printf("received=%llu lost=%llu out_of_order=%llu unknown_order=%llu bad_size=%llu\n",
                (unsigned long long)received, (unsigned long long)lost,
                (unsigned long long)out_of_order, (unsigned long long)unknown_order,
                (unsigned long long)bad_size);
    auto bb = book.best_bid();
    auto ba = book.best_ask();
    if (bb) std::printf("best bid: %lld x %llu\n", (long long)bb->first, (unsigned long long)bb->second);
    if (ba) std::printf("best ask: %lld x %llu\n", (long long)ba->first, (unsigned long long)ba->second);
    std::printf("open orders in book: %zu\nlatency samples written to %s\n", book.open_orders(), out_csv);
    close(fd);
    return 0;
}