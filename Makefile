CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -I.

all: build/exchange_sim build/feed_handler build/test_core

build:
	mkdir -p build

build/exchange_sim: exchange_sim/main.cpp exchange_sim/matching_engine.hpp common/protocol.hpp | build
	$(CXX) $(CXXFLAGS) $< -o $@

build/feed_handler: feed_handler/main.cpp feed_handler/order_book.hpp common/protocol.hpp | build
	$(CXX) $(CXXFLAGS) $< -o $@

build/test_core: tests/test_core.cpp exchange_sim/matching_engine.hpp feed_handler/order_book.hpp common/protocol.hpp | build
	$(CXX) $(CXXFLAGS) -UNDEBUG $< -o $@

test: build/test_core
	./build/test_core

clean:
	rm -rf build latency.csv latency_hist.png

.PHONY: all test clean
