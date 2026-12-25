#include <cassert>
#include <cstdio>
#include <random>
#include <vector>

#include "common/protocol.hpp"
#include "exchange_sim/matching_engine.hpp"
#include "feed_handler/order_book.hpp"

static MdMessage to_msg(const Event& e) {
    MdMessage m{};
    m.type = e.type; m.side = e.side; m.order_id = e.order_id; m.price = e.price; m.qty = e.qty;
    return m;
}

static void test_resting_order() {
    MatchingEngine eng; std::vector<Event> ev;
    eng.submit_limit(Side::Buy, 100, 10, ev);
    assert(ev.size() == 1 && ev[0].type == MsgType::Add);
    assert(eng.best_bid_price() == 100 && !eng.best_ask_price());
}

static void test_full_match() {
    MatchingEngine eng; std::vector<Event> ev;
    eng.submit_limit(Side::Buy, 100, 10, ev); ev.clear();
    eng.submit_limit(Side::Sell, 100, 10, ev);
    assert(ev.size() == 1 && ev[0].type == MsgType::Trade && ev[0].qty == 10 && ev[0].price == 100);
    assert(eng.open_orders() == 0);
}

static void test_partial_match_rests_remainder() {
    MatchingEngine eng; std::vector<Event> ev;
    eng.submit_limit(Side::Buy, 100, 4, ev); ev.clear();
    eng.submit_limit(Side::Sell, 100, 10, ev);
    assert(ev.size() == 2);
    assert(ev[0].type == MsgType::Trade && ev[0].qty == 4);
    assert(ev[1].type == MsgType::Add && ev[1].qty == 6 && ev[1].side == Side::Sell);
    assert(eng.best_ask_price() == 100 && !eng.best_bid_price());
}

static void test_price_time_priority() {
    MatchingEngine eng; std::vector<Event> ev;
    uint64_t first  = eng.submit_limit(Side::Buy, 100, 5, ev);
    uint64_t second = eng.submit_limit(Side::Buy, 100, 5, ev);
    uint64_t better = eng.submit_limit(Side::Buy, 101, 5, ev);
    ev.clear();
    eng.submit_limit(Side::Sell, 100, 15, ev);
    assert(ev.size() == 3);
    assert(ev[0].order_id == better && ev[0].price == 101);  // best price first
    assert(ev[1].order_id == first);                          // then the oldest at same price
    assert(ev[2].order_id == second);
}

static void test_cancel() {
    MatchingEngine eng; std::vector<Event> ev;
    uint64_t id = eng.submit_limit(Side::Sell, 105, 7, ev); ev.clear();
    eng.cancel(id, ev);
    assert(ev.size() == 1 && ev[0].type == MsgType::Cancel && ev[0].qty == 7);
    ev.clear();
    eng.cancel(id, ev);                                       // already gone => no event
    assert(ev.empty() && eng.open_orders() == 0);
}

// Feed the engine's events into the order book and check both agree after every step.
static void test_book_matches_engine_random() {
    MatchingEngine eng; OrderBook book;
    std::mt19937_64 rng(1);
    std::vector<uint64_t> ids; std::vector<Event> ev;
    for (int i = 0; i < 200000; ++i) {
        ev.clear();
        if (!ids.empty() && rng() % 100 < 25) eng.cancel(ids[rng() % ids.size()], ev);
        else ids.push_back(eng.submit_limit((rng() & 1) ? Side::Buy : Side::Sell,
                                            10000 + (int64_t)(rng() % 21) - 10,
                                            1 + (uint32_t)(rng() % 100), ev));
        for (const Event& e : ev) assert(book.on_message(to_msg(e)));

        auto bb = book.best_bid(); auto ba = book.best_ask();
        assert(eng.best_bid_price().has_value() == bb.has_value());
        assert(eng.best_ask_price().has_value() == ba.has_value());
        if (bb) assert(*eng.best_bid_price() == bb->first);
        if (ba) assert(*eng.best_ask_price() == ba->first);
        assert(eng.open_orders() == book.open_orders());
        if (bb && ba) assert(bb->first < ba->first);          // buyers never above sellers
    }
}

int main() {
    test_resting_order();
    test_full_match();
    test_partial_match_rests_remainder();
    test_price_time_priority();
    test_cancel();
    test_book_matches_engine_random();
    std::puts("all tests passed");
    return 0;
}