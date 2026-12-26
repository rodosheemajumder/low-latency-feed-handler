CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -pthread -I.

HDRS = common/protocol.hpp \
       exchange_sim/matching_engine.hpp \
       feed_handler/order_book.hpp \
       lib/spsc_queue.hpp \
       lib/mutex_queue.hpp

all: build/exchange_sim build/feed_handler build/test_core build/test_queue build/queue_bench

build:
	mkdir -p build

build/exchange_sim: exchange_sim/main.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@

build/feed_handler: feed_handler/main.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@

build/test_core: tests/test_core.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) -UNDEBUG $< -o $@

build/test_queue: tests/test_queue.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@

build/queue_bench: bench/queue_bench.cpp $(HDRS) | build
	$(CXX) $(CXXFLAGS) $< -o $@

test: build/test_core build/test_queue
	./build/test_core
	./build/test_queue

clean:
	rm -rf build latency.csv latency_hist.png

.PHONY: all test clean