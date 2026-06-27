// ======================================================================
//  libs/engine/tests/engine_test.cpp
//  End-to-end wiring: one submit() drives risk + book + event log + MD
//  together. These tests prove the components compose correctly.
// ======================================================================
#include "exchange/engine/engine.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace eng = exchange::engine;
using exchange::core::ClientId;
using exchange::core::OrderId;
using exchange::core::Price;
using exchange::core::Quantity;
using exchange::core::Side;
using exchange::matching::NewOrder;
namespace ps = exchange::persistence;

using TestEngine = eng::Engine<1024, 4096>;

namespace {
NewOrder ord(std::uint64_t id, std::uint64_t client, Side s, std::int64_t px,
             std::uint64_t qty) {
    return NewOrder{OrderId{id}, ClientId{client}, s, Price::fromTicks(px), Quantity{qty}};
}

std::unique_ptr<TestEngine> makeEngine() {
    auto e = std::make_unique<TestEngine>(Price::fromTicks(0));
    e->registerAccount(ClientId{1}, exchange::risk::Limits{});
    e->registerAccount(ClientId{2}, exchange::risk::Limits{});
    return e;
}

// Count records of a given type in the log via replay.
std::size_t countType(ps::EventLog& log, ps::EventType type) {
    std::size_t n = 0;
    log.replay([&](const ps::EventHeader& h, std::span<const std::byte>) {
        if (h.type == static_cast<std::uint16_t>(type)) ++n;
    });
    return n;
}
}  // namespace

TEST(Engine, RiskRejectShortCircuitsBeforeBook) {
    auto e = makeEngine();
    // Unknown client 99 -> risk rejects, book untouched, reject logged.
    auto r = e->submit(ord(1, 99, Side::Buy, 100, 10), /*ts=*/1);
    EXPECT_FALSE(r.accepted());
    EXPECT_EQ(r.risk, exchange::risk::Decision::UnknownAccount);
    EXPECT_TRUE(e->book().empty());
    EXPECT_EQ(countType(e->log(), ps::EventType::OrderRejected), 1u);
    EXPECT_EQ(countType(e->log(), ps::EventType::NewOrder), 0u);
}

TEST(Engine, RestingOrderLogsNewOrderAndUpdatesMd) {
    auto e = makeEngine();
    auto r = e->submit(ord(1, 1, Side::Buy, 100, 10), 1);
    EXPECT_TRUE(r.accepted());
    EXPECT_TRUE(r.book.rested);
    EXPECT_EQ(countType(e->log(), ps::EventType::NewOrder), 1u);
    EXPECT_EQ(countType(e->log(), ps::EventType::OrderAccepted), 1u);
    // MD sees the new bid as top of book.
    EXPECT_EQ(e->marketData().bestBid(), Price::fromTicks(100));
    EXPECT_EQ(e->marketData().bestBidQty().value(), 10u);
    // Risk tracked the resting order.
    EXPECT_EQ(e->risk().openOrders(ClientId{1}), 1u);
}

TEST(Engine, CrossingOrderFansOutToLogMdAndRisk) {
    auto e = makeEngine();
    e->submit(ord(1, 1, Side::Sell, 100, 10), 1);   // client1 rests an ask
    auto r = e->submit(ord(2, 2, Side::Buy, 100, 10), 2);   // client2 crosses fully

    EXPECT_TRUE(r.accepted());
    EXPECT_EQ(r.book.filled.value(), 10u);
    EXPECT_FALSE(r.book.rested);

    // Event log: 2x NEW_ORDER + 1x TRADE_EXECUTED.
    EXPECT_EQ(countType(e->log(), ps::EventType::NewOrder), 2u);
    EXPECT_EQ(countType(e->log(), ps::EventType::TradeExecuted), 1u);

    // Market data: trade recorded, ask level cleared.
    EXPECT_TRUE(e->marketData().haveLastTrade());
    EXPECT_EQ(e->marketData().lastTrade().qty.value(), 10u);
    EXPECT_EQ(e->marketData().totalVolume(), 10u);
    EXPECT_FALSE(e->marketData().bestAsk().isValid());   // ask consumed

    // Risk positions: seller (client1) short 10, buyer (client2) long 10.
    EXPECT_EQ(e->risk().position(ClientId{1}), -10);
    EXPECT_EQ(e->risk().position(ClientId{2}), 10);
}

TEST(Engine, PartialCrossUpdatesDepthAndRestsRemainder) {
    auto e = makeEngine();
    e->submit(ord(1, 1, Side::Sell, 100, 4), 1);          // ask 4
    auto r = e->submit(ord(2, 2, Side::Buy, 100, 10), 2); // fills 4, rests 6 as bid
    EXPECT_EQ(r.book.filled.value(), 4u);
    EXPECT_TRUE(r.book.rested);
    EXPECT_FALSE(e->marketData().bestAsk().isValid());    // ask gone
    EXPECT_EQ(e->marketData().bestBid(), Price::fromTicks(100));   // remainder posted
    EXPECT_EQ(e->marketData().bestBidQty().value(), 6u);
    EXPECT_EQ(e->risk().position(ClientId{2}), 4);        // only the filled part
}

TEST(Engine, CancelLogsAndUpdatesMdAndRisk) {
    auto e = makeEngine();
    e->submit(ord(1, 1, Side::Buy, 100, 10), 1);
    EXPECT_EQ(e->risk().openOrders(ClientId{1}), 1u);
    const bool ok = e->cancel(OrderId{1}, ClientId{1}, Side::Buy, Price::fromTicks(100),
                              Quantity{10}, /*ts=*/2);
    EXPECT_TRUE(ok);
    EXPECT_EQ(countType(e->log(), ps::EventType::OrderCancelled), 1u);
    EXPECT_FALSE(e->marketData().bestBid().isValid());   // level removed in MD
    EXPECT_EQ(e->risk().openOrders(ClientId{1}), 0u);
    EXPECT_TRUE(e->book().empty());
}

TEST(Engine, ColdReplayRecoversTheEventStream) {
    auto e = makeEngine();
    e->submit(ord(1, 1, Side::Sell, 100, 5), 1);
    e->submit(ord(2, 2, Side::Buy, 100, 5), 2);
    // Sell rests -> NEW_ORDER + ORDER_ACCEPTED; buy crosses -> NEW_ORDER + TRADE.
    std::vector<std::uint16_t> types;
    e->log().replay([&](const ps::EventHeader& h, std::span<const std::byte>) {
        types.push_back(h.type);
    });
    ASSERT_EQ(types.size(), 4u);
    EXPECT_EQ(types[0], static_cast<std::uint16_t>(ps::EventType::NewOrder));
    EXPECT_EQ(types[1], static_cast<std::uint16_t>(ps::EventType::OrderAccepted));
    EXPECT_EQ(types[2], static_cast<std::uint16_t>(ps::EventType::NewOrder));
    EXPECT_EQ(types[3], static_cast<std::uint16_t>(ps::EventType::TradeExecuted));
}

TEST(Engine, PositionLimitRejectFlowsThrough) {
    auto e = std::make_unique<TestEngine>(Price::fromTicks(0));
    exchange::risk::Limits capped;
    capped.maxLong = 5;
    e->registerAccount(ClientId{1}, capped);            // buyer capped at +5
    e->registerAccount(ClientId{2}, exchange::risk::Limits{});  // liquidity provider

    e->submit(ord(1, 2, Side::Sell, 100, 100), 1);      // deep resting ask
    auto ok = e->submit(ord(2, 1, Side::Buy, 100, 5), 2);   // fills 5 -> realized long 5
    EXPECT_TRUE(ok.accepted());
    EXPECT_EQ(e->risk().position(ClientId{1}), 5);
    auto bad = e->submit(ord(3, 1, Side::Buy, 100, 1), 3);  // projected 6 > 5 -> reject
    EXPECT_EQ(bad.risk, exchange::risk::Decision::PositionLimit);
}
