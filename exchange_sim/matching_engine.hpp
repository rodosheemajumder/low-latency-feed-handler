#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <iterator>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

#include "common/protocol.hpp"

// What the engine reports back: "an order was added", "cancelled" or "a trade happened".
struct Event {
    MsgType  type;
    Side     side;
    uint64_t order_id;
    int64_t  price;
    uint32_t qty;
};

class MatchingEngine {
public:
    // A new order arrives. First try to match it with the other side.
    // Whatever is left over waits in the book.
    uint64_t submit_limit(Side side, int64_t price, uint32_t qty, std::vector<Event>& out) {
        uint64_t id = next_id_++;
        uint32_t remaining = qty;

        if (side == Side::Buy) match_against(asks_, side, price, remaining, out);
        else                   match_against(bids_, side, price, remaining, out);

        if (remaining > 0) {
            Level& level = (side == Side::Buy) ? bids_[price] : asks_[price];
            level.push_back({id, remaining});
            index_[id] = Loc{side, price, std::prev(level.end())};
            out.push_back({MsgType::Add, side, id, price, remaining});
        }
        return id;
    }

    // Remove a waiting order. If the id is unknown (already filled), do nothing.
    void cancel(uint64_t id, std::vector<Event>& out) {
        auto it = index_.find(id);
        if (it == index_.end()) return;
        Loc loc = it->second;
        uint32_t qty = loc.it->qty;
        if (loc.side == Side::Buy) erase_order(bids_, loc);
        else                       erase_order(asks_, loc);
        index_.erase(it);
        out.push_back({MsgType::Cancel, loc.side, id, loc.price, qty});
    }

    std::optional<int64_t> best_bid_price() const {
        if (bids_.empty()) return std::nullopt;
        return bids_.begin()->first;
    }
    std::optional<int64_t> best_ask_price() const {
        if (asks_.empty()) return std::nullopt;
        return asks_.begin()->first;
    }
    size_t open_orders() const { return index_.size(); }

private:
    struct Order { uint64_t id; uint32_t qty; };
    using Level = std::list<Order>;  // orders at one price, oldest first
    struct Loc { Side side; int64_t price; Level::iterator it; };

    std::map<int64_t, Level, std::greater<int64_t>> bids_;  // buyers, highest price first
    std::map<int64_t, Level>                        asks_;  // sellers, lowest price first
    std::unordered_map<uint64_t, Loc>               index_; // order id -> its place (fast cancel)
    uint64_t next_id_ = 1;

    // Match the incoming order against the best prices on the other side.
    template <typename Book>
    void match_against(Book& book, Side incoming, int64_t limit, uint32_t& qty, std::vector<Event>& out) {
        Side maker_side = (incoming == Side::Buy) ? Side::Sell : Side::Buy;
        while (qty > 0 && !book.empty()) {
            auto level_it = book.begin();
            int64_t level_price = level_it->first;
            bool crosses = (incoming == Side::Buy) ? (level_price <= limit) : (level_price >= limit);
            if (!crosses) break;

            Level& level = level_it->second;
            while (qty > 0 && !level.empty()) {
                Order& maker = level.front();            // oldest order first
                uint32_t fill = std::min(qty, maker.qty);
                out.push_back({MsgType::Trade, maker_side, maker.id, level_price, fill});
                maker.qty -= fill;
                qty -= fill;
                if (maker.qty == 0) {
                    index_.erase(maker.id);
                    level.pop_front();
                }
            }
            if (level.empty()) book.erase(level_it);
        }
    }

    template <typename Book>
    static void erase_order(Book& book, const Loc& loc) {
        auto level_it = book.find(loc.price);
        level_it->second.erase(loc.it);
        if (level_it->second.empty()) book.erase(level_it);
    }
};