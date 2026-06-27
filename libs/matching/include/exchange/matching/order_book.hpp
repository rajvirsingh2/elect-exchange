// ======================================================================
//  exchange/matching/order_book.hpp
//  Single-symbol, price-time-priority limit order book.
//
//  Layout (see ADR-0003):
//    * Each side is a contiguous array of price levels indexed by
//      (price_ticks - floorTicks) -> O(1) level access, no tree walk.
//    * Each level is an intrusive FIFO (head/tail slot indices) over a
//      pre-allocated order pool -> time priority, zero per-order alloc.
//    * Best bid/ask are cached as level indices; on depletion we advance
//      to the next occupied level via a per-side bitmask (ADR-0014).
//    * O(1) cancel via an id -> pool-slot index.
//
//  Single-threaded by design: one book is owned by one matching thread
//  (one symbol shard). Cross-thread handoff happens via SpscRing, outside.
// ======================================================================
#pragma once

#include "exchange/core/flat_hash_index.hpp"
#include "exchange/core/types.hpp"
#include "exchange/matching/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace exchange::matching {

template <std::size_t NumLevels, std::size_t MaxOrders>
class OrderBook {
    static_assert(NumLevels >= 1, "need at least one price level");
    static_assert(MaxOrders >= 1, "need at least one order slot");

  public:
    // floorPrice maps to level index 0; the book spans
    // [floorPrice, floorPrice + NumLevels) ticks.
    explicit OrderBook(Price floorPrice) noexcept : floorTicks_{floorPrice.ticks()} {
        // Build the pool free-list: 0 -> 1 -> ... -> MaxOrders-1 -> nil.
        for (std::uint32_t i = 0; i < MaxOrders; ++i) {
            pool_[i].next = (i + 1 < MaxOrders) ? (i + 1) : kNil;
        }
        freeHead_ = 0;
    }

    // Self-trade prevention policy (default: off, preserves raw matching).
    void setSelfTradePolicy(SelfTradePolicy p) noexcept { stp_ = p; }

    // Add a limit order: match against the opposite side (price-time), then
    // rest any remainder. `sink(const Trade&)` is invoked per execution —
    // pass a lambda that pushes into an SpscRing on the hot path.
    template <typename TradeSink>
    AddResult addLimit(const NewOrder& o, TradeSink&& sink) noexcept {
        const std::int64_t idx = levelIndex(o.price);
        if (idx < 0 || idx >= static_cast<std::int64_t>(NumLevels)) {
            return {AddStatus::RejectedPriceBand, {}, {}, false};
        }
        if (locate_.find(toKey(o.id)) != Index::kNil) {
            return {AddStatus::RejectedDuplicateId, {}, {}, false};
        }

        // Fill-or-kill: bail out *before* touching the book if the full size
        // cannot cross right now. (Assumes STP None, the default; STP that
        // removes liquidity mid-match is out of scope for the FOK guarantee.)
        if (o.tif == TimeInForce::FOK && !fullyFillable(o.side, idx, o.qty)) {
            return {AddStatus::RejectedFillOrKill, {}, {}, false};
        }

        stpAbort_ = false;
        Quantity remaining = o.qty;
        if (o.side == Side::Buy) {
            remaining = matchAgainstAsks(o, idx, remaining, sink);
        } else {
            remaining = matchAgainstBids(o, idx, remaining, sink);
        }

        const Quantity filled{o.qty.value() - remaining.value()};

        if (remaining.isZero() || stpAbort_) {
            return {AddStatus::Accepted, filled, {}, false};
        }

        // IOC / FOK: never rest. (A FOK that reached here matched in full above,
        // so remaining is already zero; IOC simply drops its remainder.)
        if (o.tif != TimeInForce::GTC) {
            return {AddStatus::Accepted, filled, {}, false};
        }

        // Rest the remainder at its own level.
        const std::uint32_t slot = alloc();
        if (slot == kNil) {
            // Couldn't post remainder; report what we filled.
            return {AddStatus::RejectedBookFull, filled, {}, false};
        }
        pool_[slot] = Node{o.id, o.client, o.price, remaining, o.side, kNil, kNil};
        appendToLevel(side(o.side)[static_cast<std::size_t>(idx)], slot);
        locate_.insert(toKey(o.id), slot);
        updateBestOnInsert(o.side, idx);
        return {AddStatus::Accepted, filled, remaining, true};
    }

    // Remove a resting order. Returns false if the id isn't resting.
    bool cancel(OrderId id) noexcept {
        const std::uint32_t slot = locate_.find(toKey(id));
        if (slot == Index::kNil) {
            return false;
        }
        Node&               n    = pool_[slot];
        const std::int64_t  idx  = levelIndex(n.price);
        Level&              lvl  = side(n.side)[static_cast<std::size_t>(idx)];

        unlinkFromLevel(lvl, slot);
        locate_.erase(toKey(id));
        free(slot);
        if (lvl.head == kNil) {
            recomputeBestAfterEmpty(n.side, idx);
        }
        return true;
    }

    // --- Observers --------------------------------------------------------
    [[nodiscard]] Price bestBid() const noexcept {
        return bestBidIdx_ < 0 ? Price::invalid() : priceAt(bestBidIdx_);
    }
    [[nodiscard]] Price bestAsk() const noexcept {
        return bestAskIdx_ < 0 ? Price::invalid() : priceAt(bestAskIdx_);
    }
    [[nodiscard]] Quantity qtyAt(Side s, Price p) const noexcept {
        const std::int64_t idx = levelIndex(p);
        if (idx < 0 || idx >= static_cast<std::int64_t>(NumLevels)) {
            return Quantity{0};
        }
        return side(s)[static_cast<std::size_t>(idx)].total;
    }
    [[nodiscard]] bool empty() const noexcept { return locate_.empty(); }

  private:
    static constexpr std::uint32_t kNil   = 0xFFFF'FFFFu;
    static constexpr std::size_t   kWords = (NumLevels + 63) / 64;
    using Mask  = std::array<std::uint64_t, kWords>;
    using Index = core::FlatHashIndex<core::nextPow2AtLeast(MaxOrders * 2)>;

    struct Node {
        OrderId       id{};
        ClientId      client{};
        Price         price{};
        Quantity      qty{};
        Side          side{};
        std::uint32_t next{kNil};   // intrusive FIFO (toward tail) / free-list
        std::uint32_t prev{kNil};
    };

    struct Level {
        Quantity      total{};
        std::uint32_t head{kNil};   // FIFO front: oldest order (time priority)
        std::uint32_t tail{kNil};   // FIFO back:  newest order
    };

    // --- index <-> price --------------------------------------------------
    [[nodiscard]] std::int64_t levelIndex(Price p) const noexcept {
        return p.ticks() - floorTicks_;
    }
    [[nodiscard]] Price priceAt(std::int64_t idx) const noexcept {
        return Price::fromTicks(floorTicks_ + idx);
    }

    [[nodiscard]] std::array<Level, NumLevels>& side(Side s) noexcept {
        return s == Side::Buy ? bids_ : asks_;
    }
    [[nodiscard]] const std::array<Level, NumLevels>& side(Side s) const noexcept {
        return s == Side::Buy ? bids_ : asks_;
    }

    static std::uint64_t toKey(OrderId id) noexcept {
        return static_cast<std::uint64_t>(id);
    }

    // --- pool -------------------------------------------------------------
    [[nodiscard]] std::uint32_t alloc() noexcept {
        if (freeHead_ == kNil) {
            return kNil;
        }
        const std::uint32_t slot = freeHead_;
        freeHead_                = pool_[slot].next;
        return slot;
    }
    void free(std::uint32_t slot) noexcept {
        pool_[slot].next = freeHead_;
        freeHead_        = slot;
    }

    // --- intrusive FIFO ---------------------------------------------------
    void appendToLevel(Level& lvl, std::uint32_t slot) noexcept {
        pool_[slot].prev = lvl.tail;
        pool_[slot].next = kNil;
        if (lvl.tail == kNil) {
            lvl.head = slot;
        } else {
            pool_[lvl.tail].next = slot;
        }
        lvl.tail = slot;
        lvl.total += pool_[slot].qty;
    }

    void unlinkFromLevel(Level& lvl, std::uint32_t slot) noexcept {
        Node& n = pool_[slot];
        if (n.prev != kNil) {
            pool_[n.prev].next = n.next;
        } else {
            lvl.head = n.next;
        }
        if (n.next != kNil) {
            pool_[n.next].prev = n.prev;
        } else {
            lvl.tail = n.prev;
        }
        lvl.total -= n.qty;
    }

    // --- best-index maintenance (bitmask summary, ADR-0014) ---------------
    // Occupancy is mirrored in a per-side bitmask so advancing the best price
    // after a level empties is O(NumLevels/64) words via ctz/clz, not an
    // O(NumLevels) linear scan over a sparse book.
    void updateBestOnInsert(Side s, std::int64_t idx) noexcept {
        const auto u = static_cast<std::size_t>(idx);
        if (s == Side::Buy) {
            setBit(bidMask_, u);
            if (idx > bestBidIdx_) bestBidIdx_ = idx;            // highest bid
        } else {
            setBit(askMask_, u);
            if (bestAskIdx_ < 0 || idx < bestAskIdx_) bestAskIdx_ = idx;  // lowest ask
        }
    }
    // Called exactly when level `emptied` becomes empty. Clear its occupancy
    // bit; if it was the best, jump to the next occupied level via the mask.
    void recomputeBestAfterEmpty(Side s, std::int64_t emptied) noexcept {
        const auto u = static_cast<std::size_t>(emptied);
        if (s == Side::Buy) {
            clearBit(bidMask_, u);
            if (emptied == bestBidIdx_) bestBidIdx_ = highestSet(bidMask_);
        } else {
            clearBit(askMask_, u);
            if (emptied == bestAskIdx_) bestAskIdx_ = lowestSet(askMask_);
        }
    }

    // --- bitmask helpers --------------------------------------------------
    static void setBit(Mask& m, std::size_t i) noexcept {
        m[i >> 6] |= (std::uint64_t{1} << (i & 63U));
    }
    static void clearBit(Mask& m, std::size_t i) noexcept {
        m[i >> 6] &= ~(std::uint64_t{1} << (i & 63U));
    }
    // Lowest set bit index (best ask), or -1 if the mask is empty.
    static std::int64_t lowestSet(const Mask& m) noexcept {
        for (std::size_t w = 0; w < kWords; ++w) {
            if (m[w] != 0) {
                return static_cast<std::int64_t>(w) * 64 + __builtin_ctzll(m[w]);
            }
        }
        return -1;
    }
    // Highest set bit index (best bid), or -1 if the mask is empty.
    static std::int64_t highestSet(const Mask& m) noexcept {
        for (std::size_t w = kWords; w-- > 0;) {
            if (m[w] != 0) {
                return static_cast<std::int64_t>(w) * 64 + 63 - __builtin_clzll(m[w]);
            }
        }
        return -1;
    }

    // Can `need` cross in full right now against the opposite side, within the
    // taker's limit price? Sums resting depth across crossable levels and
    // short-circuits as soon as it reaches the target. Read-only (no effects).
    [[nodiscard]] bool fullyFillable(Side takerSide, std::int64_t limitIdx,
                                     Quantity need) const noexcept {
        const std::uint64_t want = need.value();
        std::uint64_t acc = 0;
        if (takerSide == Side::Buy) {                 // cross asks at idx in [best, limit]
            for (std::int64_t i = bestAskIdx_; i >= 0 && i <= limitIdx; ++i) {
                acc += asks_[static_cast<std::size_t>(i)].total.value();
                if (acc >= want) return true;
            }
        } else {                                      // cross bids at idx in [limit, best]
            for (std::int64_t i = bestBidIdx_; i >= limitIdx && i >= 0; --i) {
                acc += bids_[static_cast<std::size_t>(i)].total.value();
                if (acc >= want) return true;
            }
        }
        return acc >= want;
    }

    // --- matching cores ---------------------------------------------------
    // A buy crosses asks priced <= its limit, cheapest first (lowest index).
    template <typename TradeSink>
    Quantity matchAgainstAsks(const NewOrder& taker, std::int64_t limitIdx,
                              Quantity remaining, TradeSink& sink) noexcept {
        while (!remaining.isZero() && !stpAbort_ && bestAskIdx_ >= 0 && bestAskIdx_ <= limitIdx) {
            remaining = drainLevel(asks_[static_cast<std::size_t>(bestAskIdx_)],
                                   taker.id, taker.client, remaining, sink);
            if (asks_[static_cast<std::size_t>(bestAskIdx_)].head == kNil) {
                recomputeBestAfterEmpty(Side::Sell, bestAskIdx_);
            }
        }
        return remaining;
    }
    // A sell crosses bids priced >= its limit, richest first (highest index).
    template <typename TradeSink>
    Quantity matchAgainstBids(const NewOrder& taker, std::int64_t limitIdx,
                              Quantity remaining, TradeSink& sink) noexcept {
        while (!remaining.isZero() && !stpAbort_ && bestBidIdx_ >= 0 && bestBidIdx_ >= limitIdx) {
            remaining = drainLevel(bids_[static_cast<std::size_t>(bestBidIdx_)],
                                   taker.id, taker.client, remaining, sink);
            if (bids_[static_cast<std::size_t>(bestBidIdx_)].head == kNil) {
                recomputeBestAfterEmpty(Side::Buy, bestBidIdx_);
            }
        }
        return remaining;
    }

    // Consume makers at a single level in FIFO (time-priority) order.
    template <typename TradeSink>
    Quantity drainLevel(Level& lvl, OrderId takerId, ClientId takerClient,
                        Quantity remaining, TradeSink& sink) noexcept {
        while (!remaining.isZero() && lvl.head != kNil) {
            const std::uint32_t slot = lvl.head;
            Node&               m    = pool_[slot];
            if (stp_ != SelfTradePolicy::None && m.client == takerClient) {
                if (stp_ == SelfTradePolicy::CancelAggressor) {
                    stpAbort_ = true;
                    break;  // cancel the incoming remainder
                }
                  // CancelResting: drop the same-client resting maker; no trade.
                lvl.head = m.next;
                if (lvl.head == kNil) lvl.tail = kNil;
                else                  pool_[lvl.head].prev = kNil;
                lvl.total -= m.qty;
                locate_.erase(toKey(m.id));
                free(slot);
                continue;
            }

            // Trade: the taker takes the smaller of the two remaining sizes at
            // the resting maker's price (price-time priority, maker price wins).
            const Quantity q = (remaining < m.qty) ? remaining : m.qty;
            sink(Trade{m.id, takerId, m.price, q, m.client, takerClient});
            remaining -= q;
            m.qty     -= q;
            lvl.total -= q;
            if (m.qty.isZero()) {
                lvl.head = m.next;                       // pop fully-filled maker
                if (lvl.head == kNil) lvl.tail = kNil;
                else                  pool_[lvl.head].prev = kNil;
                locate_.erase(toKey(m.id));
                free(slot);
            }
        }
        return remaining;
    }

    // --- state ------------------------------------------------------------
    std::int64_t                 floorTicks_;
    std::array<Level, NumLevels> bids_{};
    std::array<Level, NumLevels> asks_{};
    std::array<Node,  MaxOrders> pool_{};
    std::uint32_t                freeHead_{kNil};
    std::int64_t                 bestBidIdx_{-1};
    std::int64_t                 bestAskIdx_{-1};
    Mask                         bidMask_{};
    Mask                         askMask_{};
    Index                        locate_{};
    SelfTradePolicy              stp_{SelfTradePolicy::None};
    bool                         stpAbort_{false};
};

}  // namespace exchange::matching
