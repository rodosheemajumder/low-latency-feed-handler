# Low-Latency Feed Handler

**A mini stock-market data pipeline in C++17 and Python, built to study latency on the receive path.**

A simulated exchange matches orders and broadcasts every event over UDP. A feed handler receives the stream, rebuilds the order book, detects lost packets and measures how long each message took. The receive path can run on one thread, or hand packets to a second thread through either a **mutex queue** or a **lock-free queue**, so the three designs can be compared with real measurements.

---

## Table of Contents

- [Overview](#overview)
- [Features](#features)
- [System Architecture](#system-architecture)
- [Tech Stack](#tech-stack)
- [Project Structure](#project-structure)
- [Getting Started](#getting-started)
- [Deployment](#deployment)
- [Command-Line Reference](#command-line-reference)
- [Data](#data)
- [How It Works](#how-it-works)
- [Results](#results)
- [Testing](#testing)
- [Key Terms](#key-terms)
- [Limitations](#limitations)
- [Roadmap](#roadmap)

---

## Overview

When people trade stocks, the exchange constantly announces what is happening: "someone wants to buy 100 shares at 50", "that order was cancelled", "a trade just happened". Trading firms receive this stream and must read it in microseconds, because a slower program acts on prices that have already changed.

This project builds both sides of that stream:

- **`exchange_sim`**: a simulated exchange with a matching engine (best price first, oldest order first at equal prices). It creates random orders and broadcasts every resulting event as a UDP packet.
- **`feed_handler`**: receives the packets, rebuilds the order book, detects lost packets using sequence numbers and records per-packet latency.

The feed handler runs in three modes so the designs can be compared:

| Mode | What happens |
| --- | --- |
| `direct` | One thread receives the packet and updates the book |
| `mutex` | Receiver thread → mutex-protected queue → book thread |
| `spsc` | Receiver thread → lock-free single-producer/single-consumer queue → book thread |

---

## Features

- Matching engine with price-time priority, limit orders and cancels
- UDP communication between two separate programs
- Order book rebuilt purely from the incoming messages
- Packet-loss and out-of-order detection using sequence numbers
- Per-packet latency measurement with p50 / p99 / p99.9 reporting and histograms
- Hand-written lock-free SPSC ring buffer (acquire/release atomics, head and tail on separate cache lines)
- Mutex queue with the same interface, used as a baseline
- Queue micro-benchmark (throughput and latency) comparing the two queues
- Automated tests, including a randomized test over 200,000 orders and a two-thread test passing 2 million items through each queue

---

## System Architecture

```
exchange_sim                          feed_handler                            analysis/
┌──────────────────────┐    UDP     ┌───────────────────────────────────┐    ┌────────────────────┐
│ random order flow    │  packets   │ receiver thread                   │    │ plot_latency.py    │
│ matching engine      │ ─────────► │  - sequence-gap detection         │    │ p50 / p99 / p99.9  │
│ (price-time priority)│            │  - direct: update the book        │    │ latency histogram  │
└──────────────────────┘            │  - queued: push into the queue    │    └────────────────────┘
                                    │                  │                │              ▲
                                    │                  ▼                │              │ CSV
                                    │ book thread: pop from the queue,  │ ─────────────┘
                                    │ update the order book, log timing │
                                    └───────────────────────────────────┘
```

Two timings are recorded for every packet:

- **net**: time from the exchange sending the packet to the receiver thread getting it
- **total**: time from sending to the order book being updated (includes queue time in the queued modes)

---

## Tech Stack

| Area | Used |
| --- | --- |
| Languages | C++17, Python 3 |
| Networking | POSIX sockets, UDP |
| Concurrency | `std::thread`, `std::mutex`, `std::atomic` (acquire/release ordering) |
| Timing | `clock_gettime(CLOCK_MONOTONIC)` |
| Data structures | `std::map`, `std::list`, `std::unordered_map`, ring buffer |
| Build and test | `make`, `g++` / `clang++`, assertion-based tests |
| Analysis | Python standard library, `matplotlib` |
| Platform | Developed and measured on macOS; builds on Linux |
| Version control | Git, GitHub |

---

## Project Structure

```
low-latency-feed-handler/
├── common/
│   └── protocol.hpp              packet format shared by both programs
├── exchange_sim/
│   ├── matching_engine.hpp       matching engine (price-time priority)
│   └── main.cpp                  order generator and UDP sender
├── feed_handler/
│   ├── order_book.hpp            order book rebuilt from the feed
│   └── main.cpp                  UDP receiver, queue modes, latency logging
├── lib/
│   ├── spsc_queue.hpp            lock-free SPSC ring buffer
│   └── mutex_queue.hpp           mutex-based queue (baseline)
├── bench/
│   └── queue_bench.cpp           mutex vs lock-free micro-benchmark
├── tests/
│   ├── test_core.cpp             matching engine and order book tests
│   └── test_queue.cpp            queue correctness tests
├── analysis/
│   └── plot_latency.py           percentiles and histogram
├── docs/                         result graphs and screenshots
├── Makefile
├── LICENSE
└── README.md
```

---

## Getting Started

### Prerequisites

- A C++17 compiler (`g++` or `clang++`) and `make`
  - macOS: run `xcode-select --install` once
  - Linux: `sudo apt install build-essential`
- Python 3 (only for the analysis script)
- Git

### 1. Clone and build

```bash
git clone https://github.com/rodosheemajumder/low-latency-feed-handler.git
cd low-latency-feed-handler
make
```

### 2. Run the tests

```bash
make test
```

Expected output ends with `all tests passed` and `all queue tests passed`.

### 3. Run the pipeline

Open two terminals in the project folder. **Start the feed handler first**, then the exchange.

```bash
# Terminal 1
./build/feed_handler 9000 latency.csv direct

# Terminal 2
./build/exchange_sim 127.0.0.1 9000 200000 50000
```

The feed handler exits about 2 seconds after the data stops and prints a summary. Use `mutex` or `spsc` instead of `direct` to run the other modes.

### 4. Analyse the results

```bash
python3 -m venv .venv
source .venv/bin/activate
pip install matplotlib

python3 analysis/plot_latency.py latency.csv
```

This prints p50 / p99 / p99.9 / max and saves `latency_hist.png`.

### 5. Compare the queues on their own

```bash
./build/queue_bench
```

---

## Deployment

This project is a command-line program, not a web service, so there is nothing to deploy. Cloning the repository and running the steps above takes a couple of minutes.

---

## Command-Line Reference

| Program | Arguments (all optional) |
| --- | --- |
| `./build/feed_handler` | `[port=9000] [out_csv=latency.csv] [mode=direct\|mutex\|spsc]` |
| `./build/exchange_sim` | `[host=127.0.0.1] [port=9000] [num_orders=200000] [orders_per_sec=50000]` |
| `./build/queue_bench` | `[capacity=65536] [throughput_items=5000000] [latency_items=500000] [latency_rate=500000]` |
| `python3 analysis/plot_latency.py` | `[csv_file=latency.csv]` |

---

## Data

There is no external dataset. `exchange_sim` generates synthetic orders: 80% new limit orders (random side, price within ±10 ticks of 100.00, quantity 1–100) and 20% cancels of earlier orders. The random generator uses a fixed seed (42), so every run produces the same sequence of orders. Prices are integers in ticks (10000 = 100.00) to avoid floating-point rounding.

---

## How It Works

1. `exchange_sim` generates an order. The matching engine matches it against the opposite side (best price first; oldest order first at the same price) and emits **Add**, **Cancel** or **Trade** events.
2. Each event becomes one fixed-size 38-byte UDP packet with a sequence number and a send timestamp.
3. `feed_handler` blocks on `recvfrom()`, stamps the arrival time and checks the sequence number. A jump means packets were lost; a lower number means out of order.
4. In `direct` mode the same thread updates the order book. In `mutex` and `spsc` modes the packet is pushed into a queue and a second thread pops it and updates the book.
5. Timings are written to a CSV file. `plot_latency.py` turns them into percentiles and a histogram.

Design decisions:

- **Matching engine:** each price level is a FIFO `std::list` (time priority), levels are in a `std::map` ordered best price first, and a hash map from order id to list position makes cancels direct.
- **Lock-free queue:** the producer writes the data, then publishes it with a `release` store of the tail index; the consumer reads the tail with `acquire`, so it never sees half-written data. `head_` and `tail_` sit on separate cache lines to avoid false sharing.
- **No allocation while receiving:** the timing buffer is reserved once at startup.

---

## Results

Measured on a MacBook Air (macOS), both programs on the same machine over loopback. 200,000 orders at 50,000 orders/sec produced 233,265 messages, and all 233,265 were received in every run. The order book ended with 24,045 open orders in all three modes, matching the exchange. **Each mode was run once; treat the numbers as indicative.**

### Feed handler, send → book updated (µs)

| Mode | p50 | p99 | p99.9 | max |
| --- | --- | --- | --- | --- |
| direct | 153 | 173 | 215 | 3,587 |
| mutex queue | 159 | 187 | 228 | 3,139 |
| lock-free queue | 153 | 355 | 4,466 | 104,956 |

Receive-only timing (send → received, before the queue):

| Mode | p50 | p99 |
| --- | --- | --- |
| direct | 153 | 172 |
| mutex queue | 154 | 171 |
| lock-free queue | 152 | 348 |

**What the numbers show**

- For the typical packet (p50), the lock-free queue added almost nothing (152 → 153 µs), while the mutex queue added about 5 µs (154 → 159 µs).
- The lock-free run had a much worse tail (p99 355 µs, max about 105 ms). The receive-only column was also elevated in that run (p99 348 µs), so the delay happened before the packet reached the queue. This points to operating-system scheduling noise rather than the queue, but a single run cannot prove it.

### Queue micro-benchmark

`queue_bench`: capacity 65,536; throughput with 5,000,000 items; latency with 500,000 items at 500,000 items/sec.

| Queue | Throughput (M items/s) | p50 (ns) | p99 (ns) | p99.9 (ns) |
| --- | --- | --- | --- | --- |
| mutex | 43.87 | 3,000 | 67,000 | 112,000 |
| lock-free | 25.50 | < 1,000 | < 1,000 | < 1,000 |

The clock on this machine ticks in whole microseconds, so a latency below 1 us is shown as "below 1,000 ns". In this single run the lock-free queue had much lower latency (max 57 us vs 6.35 ms for the mutex queue) but lower throughput (25.5 vs 43.9 million items per second). A likely explanation, not verified: the lock-free queue reads the other thread index on every push and pop, which moves a cache line between cores each time, while a mutex lets one thread process many items before the other gets the lock. Caching the other thread index is a known optimisation that was not tried here.

### Latency histograms

Each graph shows how many packets fell into each latency range (log scale on the vertical axis).

| direct | mutex queue | lock-free queue |
| --- | --- | --- |
| ![direct](docs/latency_direct.png) | ![mutex](docs/latency_mutex.png) | ![lock-free](docs/latency_spsc.png) |

### Sample runs

Pipeline run (feed handler output with order-book summary):

![terminal run](docs/terminal_run.png)

Tests passing:

![tests](docs/tests_passing.png)

Queue benchmark output:

![queue benchmark](docs/queue_bench.png)

---

## Testing

`make test` runs two test programs:

- **`test_core`**: resting orders, full and partial fills, price-time priority and cancels. A randomized test sends 200,000 orders and cancels through the engine, replays every event into the feed handler's book, and requires that both books agree on best bid, best ask and open-order count after every step, and that the book is never crossed.
- **`test_queue`**: FIFO order, full and empty detection and wrap-around for both queues, plus a two-thread test that passes 2,000,000 items through each queue and checks that every item arrives exactly once and in order.

---

## Key Terms

| Term | Meaning |
| --- | --- |
| Latency | How long one message takes, from sending to the book being updated |
| p50 / p99 / p99.9 | The time that 50% / 99% / 99.9% of packets beat. p99 is the "slow tail": only 1 packet in 100 is slower |
| UDP | A fast way to send packets without confirming delivery; lost packets are not resent |
| Sequence number | A counter on each packet, used to detect gaps |
| Order book | The list of waiting buy and sell orders |
| Mutex | A lock: while one thread holds it, other threads must wait |
| Lock-free queue | A queue where threads coordinate with atomic counters instead of locks |
| False sharing | Two threads slowing each other down by writing to the same cache line |

---

## Limitations

- Both programs run on one machine over loopback, so the timings measure the local network stack, not a real network.
- Absolute numbers vary a lot between sessions on the same laptop (an earlier `direct` run measured p50 = 14 µs). Compare modes only within the same session.
- Each mode was measured once. The tail of the lock-free run looks like system noise, but this needs repeated runs.
- The macOS clock used here has about 1 µs resolution, so differences below 1 µs are not visible.
- CPU pinning is not available on macOS and is not implemented.
- The feed handler does not recover from lost packets, so its book can drift after a gap.
- The queue modes busy-spin, which keeps CPU cores fully loaded.

---

## Roadmap

- [x] Lock-free SPSC queue between the receiver and a book thread, compared with a mutex queue
- [ ] Repeat each mode several times and report medians
- [ ] CPU pinning and hugepages, measured on Linux
- [ ] Profiling with `perf`
- [ ] UDP multicast

---

## License

MIT. See [LICENSE](LICENSE).