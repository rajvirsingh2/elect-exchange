// ======================================================================
//  libs/marketdata/tests/market_data_test.cpp
//  Contract for the market-data aggregator: L1, L2 depth ordering, level
//  updates/removal with best-recompute, VWAP math, and empty-book guards.
// ======================================================================
#include "exchange/marketdata/market_data.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

namespace md = exchange::marketdata;
using md::BookDelta;
using md::MarketData;
using md::TradeTick;
using exchange::core::Price;
using exchange::core::Quantity;
using exchange::core::Side;

namespace {
BookDelta bid(std::int64_t px, std::uint64_t qty) {
    return BookDelta{Side::Buy, Price::fromTicks(px), Quantity{qty}};
}
BookDelta ask(std::int64_t px, std::uint64_t qty) {
    return BookDelta{Side::Sell, Price::fromTicks(px), Quantity{qty}};
}
TradeTick trade(std::int64_t px, std::uint64_t qty) {
    return TradeTick{Price::fromTicks(px), Quantity{qty}};
}
}  // namespace

TEST(MarketData, EmptyHasNoTopOfBook) {
    MarketData m;
    EXPECT_FALSE(m.bestBid().isValid());
    EXPECT_FALSE(m.bestAsk().isValid());
    EXPECT_EQ(m.bestBidQty().value(), 0u);
    EXPECT_FALSE(m.haveLastTrade());
    EXPECT_EQ(m.totalVolume(), 0u);
    EXPECT_DOUBLE_EQ(m.vwap(), 0.0);
}

TEST(MarketData, L1FromDeltas) {
    MarketData m;
    m.onBookDelta(bid(100, 10));
    m.onBookDelta(ask(101, 5));
    EXPECT_EQ(m.bestBid(), Price::fromTicks(100));
    EXPECT_EQ(m.bestBidQty().value(), 10u);
    EXPECT_EQ(m.bestAsk(), Price::fromTicks(101));
    EXPECT_EQ(m.bestAskQty().value(), 5u);
}

TEST(MarketData, BestTracksNewBetterLevels) {
    MarketData m;
    m.onBookDelta(bid(100, 10));
    m.onBookDelta(bid(101, 7));   // better bid
    EXPECT_EQ(m.bestBid(), Price::fromTicks(101));
    EXPECT_EQ(m.bestBidQty().value(), 7u);
    m.onBookDelta(ask(105, 4));
    m.onBookDelta(ask(103, 9));   // better (lower) ask
    EXPECT_EQ(m.bestAsk(), Price::fromTicks(103));
}

TEST(MarketData, LevelUpdateOverwritesQty) {
    MarketData m;
    m.onBookDelta(bid(100, 10));
    m.onBookDelta(bid(100, 25));   // same level, new total
    EXPECT_EQ(m.bestBidQty().value(), 25u);
    EXPECT_EQ(m.bidLevels(), 1u);
}

TEST(MarketData, ZeroQtyRemovesLevelAndRecomputesBest) {
    MarketData m;
    m.onBookDelta(bid(100, 10));
    m.onBookDelta(bid(101, 5));
    EXPECT_EQ(m.bestBid(), Price::fromTicks(101));
    m.onBookDelta(bid(101, 0));    // remove best
    EXPECT_EQ(m.bestBid(), Price::fromTicks(100));
    m.onBookDelta(bid(100, 0));    // remove last
    EXPECT_FALSE(m.bestBid().isValid());
    EXPECT_EQ(m.bidLevels(), 0u);
}

TEST(MarketData, L2DepthSnapshotIsBestFirst) {
    MarketData m;
    m.onBookDelta(bid(98, 3));
    m.onBookDelta(bid(100, 1));
    m.onBookDelta(bid(99, 2));
    m.onBookDelta(ask(101, 4));
    m.onBookDelta(ask(103, 6));
    m.onBookDelta(ask(102, 5));

    std::array<MarketData::DepthLevel, 8> buf{};
    const std::size_t nb = m.snapshot(Side::Buy, buf);
    ASSERT_EQ(nb, 3u);
    EXPECT_EQ(buf[0].price, Price::fromTicks(100));  // highest bid first
    EXPECT_EQ(buf[1].price, Price::fromTicks(99));
    EXPECT_EQ(buf[2].price, Price::fromTicks(98));

    const std::size_t na = m.snapshot(Side::Sell, buf);
    ASSERT_EQ(na, 3u);
    EXPECT_EQ(buf[0].price, Price::fromTicks(101));  // lowest ask first
    EXPECT_EQ(buf[1].price, Price::fromTicks(102));
    EXPECT_EQ(buf[2].price, Price::fromTicks(103));
}

TEST(MarketData, SnapshotRespectsOutputCapacity) {
    MarketData m;
    m.onBookDelta(bid(100, 1));
    m.onBookDelta(bid(99, 1));
    m.onBookDelta(bid(98, 1));
    std::array<MarketData::DepthLevel, 2> buf{};   // only want top 2
    const std::size_t n = m.snapshot(Side::Buy, buf);
    EXPECT_EQ(n, 2u);
    EXPECT_EQ(buf[0].price, Price::fromTicks(100));
    EXPECT_EQ(buf[1].price, Price::fromTicks(99));
}

TEST(MarketData, TradesDriveVwapVolumeAndLast) {
    MarketData m;
    m.onTrade(trade(100, 10));
    m.onTrade(trade(102, 5));
    EXPECT_EQ(m.totalVolume(), 15u);
    EXPECT_TRUE(m.haveLastTrade());
    EXPECT_EQ(m.lastTrade().price, Price::fromTicks(102));
    EXPECT_EQ(m.lastTrade().qty.value(), 5u);
    // VWAP ticks = (100*10 + 102*5) / 15 = 1510/15 = 100.6667
    EXPECT_NEAR(m.vwapTicks(), 1510.0 / 15.0, 1e-9);
    EXPECT_NEAR(m.vwap(), (1510.0 / 15.0) / static_cast<double>(Price::kScale), 1e-12);
}

TEST(MarketData, VwapHandlesLargeNotionalWithoutOverflow) {
    MarketData m;
    // priceTicks ~1e9, qty ~1e6 -> 1e15 per trade; 1000 trades -> ~1e18,
    // beyond double's exact-int range but fine for the __int128 accumulator.
    for (int i = 0; i < 1000; ++i) {
        m.onTrade(trade(1'000'000'000, 1'000'000));
    }
    EXPECT_EQ(m.totalVolume(), 1'000'000'000ull);
    EXPECT_NEAR(m.vwapTicks(), 1'000'000'000.0, 1.0);
}
