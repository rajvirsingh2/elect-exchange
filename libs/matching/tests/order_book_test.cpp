// ======================================================================
//  libs/matching/tests/order_book_test.cpp
//  Contract for the price-time-priority order book. Tests are the spec:
//  resting, crossing, price priority, time priority, partial fills,
//  cancels with best-recompute, and rejection paths.
// ======================================================================
#include "exchange/matching/order_book.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace m = exchange::matching;
using m::Price;
using m::Quantity;
using m::Side;
using Book = m::OrderBook</*NumLevels=*/1024, /*MaxOrders=*/4096>;

namespace {

// Test sink: collect trades into a vector.
struct Collector {
    std::vector<m::Trade> trades;
    void operator()(const m::Trade& t) { trades.push_back(t); }
};

m::NewOrder ord(std::uint64_t id, Side s, std::int64_t priceTicks, std::uint64_t qty) {
    return m::NewOrder{m::OrderId{id}, m::ClientId{1}, s, Price::fromTicks(priceTicks),
                       Quantity{qty}};
}

// Books are large; heap-allocate. Floor at tick 0 here for readable prices.
std::unique_ptr<Book> makeBook(std::int64_t floor = 0) {
    return std::make_unique<Book>(Price::fromTicks(floor));
}

}  // namespace

TEST(OrderBook, StartsEmpty) {
    auto b = makeBook();
    EXPECT_TRUE(b->empty());
    EXPECT_FALSE(b->bestBid().isValid());
    EXPECT_FALSE(b->bestAsk().isValid());
}

TEST(OrderBook, RestingOrderNoCrossUpdatesBook) {
    auto b = makeBook();
    Collector c;
    auto r = b->addLimit(ord(1, Side::Buy, 100, 10), c);
    EXPECT_TRUE(r.accepted());
    EXPECT_TRUE(r.rested);
    EXPECT_EQ(r.filled.value(), 0u);
    EXPECT_TRUE(c.trades.empty());
    EXPECT_EQ(b->bestBid(), Price::fromTicks(100));
    EXPECT_EQ(b->qtyAt(Side::Buy, Price::fromTicks(100)).value(), 10u);
}

TEST(OrderBook, AggressiveBuyFullyCrossesRestingAsk) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Sell, 100, 10), c);   // resting ask
    auto r = b->addLimit(ord(2, Side::Buy, 100, 10), c);   // crosses fully

    ASSERT_EQ(c.trades.size(), 1u);
    EXPECT_EQ(static_cast<std::uint64_t>(c.trades[0].makerId), 1u);
    EXPECT_EQ(static_cast<std::uint64_t>(c.trades[0].takerId), 2u);
    EXPECT_EQ(c.trades[0].price, Price::fromTicks(100));
    EXPECT_EQ(c.trades[0].qty.value(), 10u);
    EXPECT_EQ(r.filled.value(), 10u);
    EXPECT_FALSE(r.rested);
    EXPECT_FALSE(b->bestAsk().isValid());   // ask level emptied
    EXPECT_TRUE(b->empty());
}

TEST(OrderBook, BuyExecutesAtRestingMakerPriceNotTakerLimit) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Sell, 100, 5), c);          // ask @100
    b->addLimit(ord(2, Side::Buy, 105, 5), c);           // willing to pay 105
    ASSERT_EQ(c.trades.size(), 1u);
    EXPECT_EQ(c.trades[0].price, Price::fromTicks(100));  // price improvement to taker
}

TEST(OrderBook, PriceThenTimePriorityAcrossLevels) {
    auto b = makeBook();
    Collector c;
    // Asks: 101 (id1, qty5), 100 (id2, qty5), 100 (id3, qty5)
    b->addLimit(ord(1, Side::Sell, 101, 5), c);
    b->addLimit(ord(2, Side::Sell, 100, 5), c);
    b->addLimit(ord(3, Side::Sell, 100, 5), c);
    c.trades.clear();

    // Big buy @101 for 12 -> best price first (100: id2 then id3 by time),
    // then 101 (id1).
    auto r = b->addLimit(ord(9, Side::Buy, 101, 12), c);
    ASSERT_EQ(c.trades.size(), 3u);
    EXPECT_EQ(static_cast<std::uint64_t>(c.trades[0].makerId), 2u);  // 100, oldest
    EXPECT_EQ(c.trades[0].qty.value(), 5u);
    EXPECT_EQ(static_cast<std::uint64_t>(c.trades[1].makerId), 3u);  // 100, next
    EXPECT_EQ(c.trades[1].qty.value(), 5u);
    EXPECT_EQ(static_cast<std::uint64_t>(c.trades[2].makerId), 1u);  // 101
    EXPECT_EQ(c.trades[2].qty.value(), 2u);                          // partial maker
    EXPECT_EQ(r.filled.value(), 12u);
    EXPECT_FALSE(r.rested);
    // id1 has 3 left resting at 101.
    EXPECT_EQ(b->bestAsk(), Price::fromTicks(101));
    EXPECT_EQ(b->qtyAt(Side::Sell, Price::fromTicks(101)).value(), 3u);
}

TEST(OrderBook, PartialTakerRestsRemainder) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Sell, 100, 4), c);
    auto r = b->addLimit(ord(2, Side::Buy, 100, 10), c);   // eats 4, rests 6
    EXPECT_EQ(r.filled.value(), 4u);
    EXPECT_TRUE(r.rested);
    EXPECT_EQ(r.resting.value(), 6u);
    EXPECT_EQ(b->bestBid(), Price::fromTicks(100));
    EXPECT_EQ(b->qtyAt(Side::Buy, Price::fromTicks(100)).value(), 6u);
    EXPECT_FALSE(b->bestAsk().isValid());
}

TEST(OrderBook, PartialMakerFillKeepsMakerAtFront) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Sell, 100, 10), c);
    b->addLimit(ord(2, Side::Buy, 100, 3), c);     // takes 3 of maker
    EXPECT_EQ(b->qtyAt(Side::Sell, Price::fromTicks(100)).value(), 7u);
    // Maker still at front: another buy continues against the same maker.
    c.trades.clear();
    b->addLimit(ord(3, Side::Buy, 100, 2), c);
    ASSERT_EQ(c.trades.size(), 1u);
    EXPECT_EQ(static_cast<std::uint64_t>(c.trades[0].makerId), 1u);
    EXPECT_EQ(b->qtyAt(Side::Sell, Price::fromTicks(100)).value(), 5u);
}

TEST(OrderBook, CancelRemovesAndRecomputesBest) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Buy, 100, 5), c);
    b->addLimit(ord(2, Side::Buy, 101, 5), c);   // best bid
    EXPECT_EQ(b->bestBid(), Price::fromTicks(101));

    EXPECT_TRUE(b->cancel(m::OrderId{2}));
    EXPECT_EQ(b->bestBid(), Price::fromTicks(100));   // recomputed down
    EXPECT_EQ(b->qtyAt(Side::Buy, Price::fromTicks(101)).value(), 0u);

    EXPECT_FALSE(b->cancel(m::OrderId{2}));   // already gone
    EXPECT_TRUE(b->cancel(m::OrderId{1}));
    EXPECT_FALSE(b->bestBid().isValid());
    EXPECT_TRUE(b->empty());
}

TEST(OrderBook, SellSideSymmetryCrossesBids) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Buy, 100, 5), c);
    b->addLimit(ord(2, Side::Buy, 101, 5), c);
    c.trades.clear();
    // Aggressive sell @100 for 8 -> hits 101 (richest) first, then 100.
    auto r = b->addLimit(ord(9, Side::Sell, 100, 8), c);
    ASSERT_EQ(c.trades.size(), 2u);
    EXPECT_EQ(static_cast<std::uint64_t>(c.trades[0].makerId), 2u);  // 101 first
    EXPECT_EQ(c.trades[0].price, Price::fromTicks(101));
    EXPECT_EQ(static_cast<std::uint64_t>(c.trades[1].makerId), 1u);  // then 100
    EXPECT_EQ(r.filled.value(), 8u);
}

TEST(OrderBook, RejectsPriceOutsideBand) {
    auto b = makeBook(/*floor=*/1000);   // band [1000, 1000+1024)
    Collector c;
    auto below = b->addLimit(ord(1, Side::Buy, 999, 5), c);
    auto above = b->addLimit(ord(2, Side::Buy, 5000, 5), c);
    EXPECT_EQ(below.status, m::AddStatus::RejectedPriceBand);
    EXPECT_EQ(above.status, m::AddStatus::RejectedPriceBand);
    EXPECT_TRUE(b->empty());
}

TEST(OrderBook, RejectsDuplicateId) {
    auto b = makeBook();
    Collector c;
    EXPECT_TRUE(b->addLimit(ord(1, Side::Buy, 100, 5), c).accepted());
    auto dup = b->addLimit(ord(1, Side::Buy, 100, 5), c);
    EXPECT_EQ(dup.status, m::AddStatus::RejectedDuplicateId);
}

TEST(OrderBook, RejectsWhenPoolExhausted) {
    auto small = std::make_unique<m::OrderBook<16, 2>>(Price::fromTicks(0));
    Collector c;
    EXPECT_TRUE(small->addLimit(ord(1, Side::Buy, 1, 5), c).accepted());
    EXPECT_TRUE(small->addLimit(ord(2, Side::Buy, 2, 5), c).accepted());
    auto full = small->addLimit(ord(3, Side::Buy, 3, 5), c);
    EXPECT_EQ(full.status, m::AddStatus::RejectedBookFull);
}

// --- Self-trade prevention -------------------------------------------------
namespace {
m::NewOrder ordc(std::uint64_t id, std::uint64_t client, Side s, std::int64_t px,
                 std::uint64_t qty) {
    return m::NewOrder{m::OrderId{id}, m::ClientId{client}, s, Price::fromTicks(px),
                       Quantity{qty}};
}
}  // namespace

TEST(OrderBookSTP, DefaultPolicyAllowsSelfMatch) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ordc(1, 7, Side::Sell, 100, 5), c);
    auto r = b->addLimit(ordc(2, 7, Side::Buy, 100, 5), c);  // same client, default None
    EXPECT_EQ(c.trades.size(), 1u);
    EXPECT_EQ(r.filled.value(), 5u);
}

TEST(OrderBookSTP, CancelRestingDropsOwnMakerNoTrade) {
    auto b = makeBook();
    b->setSelfTradePolicy(m::SelfTradePolicy::CancelResting);
    Collector c;
    b->addLimit(ordc(1, 7, Side::Sell, 100, 5), c);          // own resting ask
    auto r = b->addLimit(ordc(2, 7, Side::Buy, 100, 5), c);  // would self-cross
    EXPECT_TRUE(c.trades.empty());                            // no self-trade
    EXPECT_FALSE(b->bestAsk().isValid());                    // own maker removed
    EXPECT_EQ(r.filled.value(), 0u);
    EXPECT_TRUE(r.rested);                                    // taker rests
    EXPECT_EQ(b->bestBid(), Price::fromTicks(100));
}

TEST(OrderBookSTP, CancelAggressorKeepsMakerDropsIncoming) {
    auto b = makeBook();
    b->setSelfTradePolicy(m::SelfTradePolicy::CancelAggressor);
    Collector c;
    b->addLimit(ordc(1, 7, Side::Sell, 100, 5), c);
    auto r = b->addLimit(ordc(2, 7, Side::Buy, 100, 5), c);
    EXPECT_TRUE(c.trades.empty());
    EXPECT_EQ(b->bestAsk(), Price::fromTicks(100));          // maker intact
    EXPECT_EQ(b->qtyAt(Side::Sell, Price::fromTicks(100)).value(), 5u);
    EXPECT_EQ(r.filled.value(), 0u);
    EXPECT_FALSE(r.rested);                                   // incoming cancelled
    EXPECT_FALSE(b->bestBid().isValid());
}

TEST(OrderBookSTP, DoesNotAffectDifferentClients) {
    auto b = makeBook();
    b->setSelfTradePolicy(m::SelfTradePolicy::CancelAggressor);
    Collector c;
    b->addLimit(ordc(1, 7, Side::Sell, 100, 5), c);
    auto r = b->addLimit(ordc(2, 8, Side::Buy, 100, 5), c);  // different client -> trades
    EXPECT_EQ(c.trades.size(), 1u);
    EXPECT_EQ(r.filled.value(), 5u);
}

TEST(OrderBookSTP, CancelRestingSkipsOwnThenMatchesOther) {
    auto b = makeBook();
    b->setSelfTradePolicy(m::SelfTradePolicy::CancelResting);
    Collector c;
    b->addLimit(ordc(1, 7, Side::Sell, 100, 5), c);   // own maker (will be dropped)
    b->addLimit(ordc(2, 9, Side::Sell, 100, 5), c);   // other client's maker
    c.trades.clear();
    auto r = b->addLimit(ordc(3, 7, Side::Buy, 100, 5), c);
    ASSERT_EQ(c.trades.size(), 1u);
    EXPECT_EQ(static_cast<std::uint64_t>(c.trades[0].makerId), 2u);  // matched the other
    EXPECT_EQ(r.filled.value(), 5u);
    EXPECT_FALSE(r.rested);
}

// --- Sparse best-index advance (bitmask summary, ADR-0014) -----------------
// Levels far apart stress the best-advance path: emptying the best must jump
// across the gap to the next occupied level, and stay correct.
TEST(OrderBookBestIndex, AdvancesAcrossSparseGaps) {
    auto b = makeBook();   // floor 0, 1024 levels
    Collector c;
    // Bids at widely-separated prices.
    b->addLimit(ord(1, Side::Buy, 10, 5), c);
    b->addLimit(ord(2, Side::Buy, 500, 5), c);
    b->addLimit(ord(3, Side::Buy, 1000, 5), c);   // best
    EXPECT_EQ(b->bestBid(), Price::fromTicks(1000));
    EXPECT_TRUE(b->cancel(m::OrderId{3}));
    EXPECT_EQ(b->bestBid(), Price::fromTicks(500));   // jumped down 500
    EXPECT_TRUE(b->cancel(m::OrderId{2}));
    EXPECT_EQ(b->bestBid(), Price::fromTicks(10));     // jumped down 490
    EXPECT_TRUE(b->cancel(m::OrderId{1}));
    EXPECT_FALSE(b->bestBid().isValid());
}

TEST(OrderBookBestIndex, AskAdvancesAcrossSparseGapsAndReinserts) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Sell, 1000, 5), c);
    b->addLimit(ord(2, Side::Sell, 50, 5), c);     // best (lowest)
    b->addLimit(ord(3, Side::Sell, 700, 5), c);
    EXPECT_EQ(b->bestAsk(), Price::fromTicks(50));
    EXPECT_TRUE(b->cancel(m::OrderId{2}));
    EXPECT_EQ(b->bestAsk(), Price::fromTicks(700));   // next lowest
    // Reinsert below: bit set again, best updates O(1).
    b->addLimit(ord(4, Side::Sell, 20, 5), c);
    EXPECT_EQ(b->bestAsk(), Price::fromTicks(20));
    // Aggressive buy sweeps both remaining ask levels in price order.
    c.trades.clear();
    auto r = b->addLimit(ord(9, Side::Buy, 1000, 30), c);
    ASSERT_EQ(c.trades.size(), 3u);
    EXPECT_EQ(c.trades[0].price, Price::fromTicks(20));
    EXPECT_EQ(c.trades[1].price, Price::fromTicks(700));
    EXPECT_EQ(c.trades[2].price, Price::fromTicks(1000));
    EXPECT_EQ(r.filled.value(), 15u);    // only 15 resting, rest of buy posts
}

// ---- Time-in-force: IOC / FOK -----------------------------------------
namespace {
m::NewOrder ordTif(std::uint64_t id, Side s, std::int64_t px, std::uint64_t qty,
                   m::TimeInForce tif) {
    return m::NewOrder{m::OrderId{id}, m::ClientId{1}, s, Price::fromTicks(px),
                       Quantity{qty}, tif};
}
}  // namespace

TEST(OrderBook, IocFillsWhatCrossesAndDropsRemainder) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Sell, 1000, 30), c);   // resting ask 30 @ 1000
    // Buy 100 @ 1000 IOC: 30 crosses, remainder must NOT rest.
    const auto r = b->addLimit(ordTif(2, Side::Buy, 1000, 100, m::TimeInForce::IOC), c);
    EXPECT_TRUE(r.accepted());
    EXPECT_EQ(r.filled.value(), 30u);
    EXPECT_EQ(r.resting.value(), 0u);
    EXPECT_FALSE(r.rested);
    EXPECT_EQ(b->qtyAt(Side::Buy, Price::fromTicks(1000)).value(), 0u);  // nothing posted
    EXPECT_FALSE(b->bestBid().isValid());
}

TEST(OrderBook, IocWithNoLiquidityFillsZeroAndRestsNothing) {
    auto b = makeBook();
    Collector c;
    const auto r = b->addLimit(ordTif(1, Side::Buy, 1000, 50, m::TimeInForce::IOC), c);
    EXPECT_TRUE(r.accepted());
    EXPECT_EQ(r.filled.value(), 0u);
    EXPECT_FALSE(r.rested);
    EXPECT_TRUE(b->empty());
    EXPECT_TRUE(c.trades.empty());
}

TEST(OrderBook, FokKilledWhenNotFullyFillableLeavesBookIntact) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Sell, 1000, 40), c);
    b->addLimit(ord(2, Side::Sell, 1001, 40), c);    // 80 total within band
    c.trades.clear();
    // FOK buy 100 @ 1001: only 80 available -> reject, ZERO trades, book intact.
    const auto r = b->addLimit(ordTif(3, Side::Buy, 1001, 100, m::TimeInForce::FOK), c);
    EXPECT_EQ(r.status, m::AddStatus::RejectedFillOrKill);
    EXPECT_FALSE(r.accepted());
    EXPECT_TRUE(c.trades.empty());
    EXPECT_EQ(b->qtyAt(Side::Sell, Price::fromTicks(1000)).value(), 40u);
    EXPECT_EQ(b->qtyAt(Side::Sell, Price::fromTicks(1001)).value(), 40u);
}

TEST(OrderBook, FokExactlyFillableExecutesInFull) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Sell, 1000, 40), c);
    b->addLimit(ord(2, Side::Sell, 1001, 60), c);
    c.trades.clear();
    const auto r = b->addLimit(ordTif(3, Side::Buy, 1001, 100, m::TimeInForce::FOK), c);
    EXPECT_TRUE(r.accepted());
    EXPECT_EQ(r.filled.value(), 100u);
    EXPECT_EQ(r.resting.value(), 0u);
    EXPECT_EQ(c.trades.size(), 2u);
    EXPECT_FALSE(b->bestAsk().isValid());            // both ask levels cleared
}

TEST(OrderBook, FokRespectsLimitPriceWhenCountingLiquidity) {
    auto b = makeBook();
    Collector c;
    b->addLimit(ord(1, Side::Sell, 1000, 50), c);
    b->addLimit(ord(2, Side::Sell, 1005, 50), c);    // above a 1000 limit
    c.trades.clear();
    // FOK buy 80 @ 1000: only 50 is within limit -> kill.
    const auto r = b->addLimit(ordTif(3, Side::Buy, 1000, 80, m::TimeInForce::FOK), c);
    EXPECT_EQ(r.status, m::AddStatus::RejectedFillOrKill);
    EXPECT_TRUE(c.trades.empty());
}
