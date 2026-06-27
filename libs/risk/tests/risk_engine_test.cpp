// ======================================================================
//  libs/risk/tests/risk_engine_test.cpp
//  Contract for the O(1) pre-trade risk gate: validity, size, position,
//  credit, rate limits, unknown account, and lifecycle state updates.
// ======================================================================
#include "exchange/risk/risk_engine.hpp"

#include <gtest/gtest.h>

#include <cstdint>

namespace r = exchange::risk;
using r::Decision;
using r::Limits;
using exchange::core::ClientId;
using exchange::core::Price;
using exchange::core::Quantity;
using exchange::core::Side;
using exchange::matching::NewOrder;

namespace {
NewOrder ord(std::uint64_t client, Side s, std::int64_t px, std::uint64_t qty,
             std::uint64_t id = 1) {
    return NewOrder{exchange::core::OrderId{id}, ClientId{client}, s,
                    Price::fromTicks(px), Quantity{qty}};
}
}  // namespace

TEST(RiskEngine, UnknownAccountRejected) {
    r::RiskEngine risk;
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 10)), Decision::UnknownAccount);
}

TEST(RiskEngine, AcceptsWithinAllLimits) {
    r::RiskEngine risk;
    risk.registerAccount(ClientId{1}, Limits{});   // permissive
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 10)), Decision::Accept);
}

TEST(RiskEngine, RejectsZeroQuantity) {
    r::RiskEngine risk;
    risk.registerAccount(ClientId{1}, Limits{});
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 0)), Decision::InvalidQuantity);
}

TEST(RiskEngine, RejectsNonPositivePrice) {
    r::RiskEngine risk;
    risk.registerAccount(ClientId{1}, Limits{});
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 0, 10)), Decision::InvalidPrice);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, -5, 10)), Decision::InvalidPrice);
}

TEST(RiskEngine, RejectsOversizeOrder) {
    r::RiskEngine risk;
    Limits l;
    l.maxOrderQty = Quantity{100};
    risk.registerAccount(ClientId{1}, l);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 100)), Decision::Accept);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 101)), Decision::OrderTooLarge);
}

TEST(RiskEngine, EnforcesLongPositionLimit) {
    r::RiskEngine risk;
    Limits l;
    l.maxLong = 50;
    risk.registerAccount(ClientId{1}, l);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 50)), Decision::Accept);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 51)), Decision::PositionLimit);
    // After buying 40, only 10 more headroom.
    risk.onFill(ClientId{1}, Side::Buy, Price::fromTicks(100), Quantity{40});
    EXPECT_EQ(risk.position(ClientId{1}), 40);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 10)), Decision::Accept);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 11)), Decision::PositionLimit);
}

TEST(RiskEngine, EnforcesShortPositionLimit) {
    r::RiskEngine risk;
    Limits l;
    l.maxShort = 30;
    risk.registerAccount(ClientId{1}, l);
    EXPECT_EQ(risk.check(ord(1, Side::Sell, 100, 30)), Decision::Accept);
    EXPECT_EQ(risk.check(ord(1, Side::Sell, 100, 31)), Decision::PositionLimit);
    risk.onFill(ClientId{1}, Side::Sell, Price::fromTicks(100), Quantity{20});
    EXPECT_EQ(risk.position(ClientId{1}), -20);
    EXPECT_EQ(risk.check(ord(1, Side::Sell, 100, 10)), Decision::Accept);
    EXPECT_EQ(risk.check(ord(1, Side::Sell, 100, 11)), Decision::PositionLimit);
}

TEST(RiskEngine, EnforcesCreditNotionalLimit) {
    r::RiskEngine risk;
    Limits l;
    l.maxOpenNotionalTicks = 1000;   // price*qty budget
    risk.registerAccount(ClientId{1}, l);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 10)), Decision::Accept);   // 1000 ok
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 11)), Decision::CreditLimit);  // 1100 > 1000
    // Existing resting exposure eats the budget.
    risk.onResting(ClientId{1}, Side::Buy, Price::fromTicks(100), Quantity{6});  // 600 used
    EXPECT_EQ(risk.openNotional(ClientId{1}), 600);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 4)), Decision::Accept);       // 600+400=1000
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 5)), Decision::CreditLimit);  // 600+500>1000
}

TEST(RiskEngine, EnforcesOpenOrderRateLimit) {
    r::RiskEngine risk;
    Limits l;
    l.maxOpenOrders = 2;
    risk.registerAccount(ClientId{1}, l);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 100, 1)), Decision::Accept);
    risk.onResting(ClientId{1}, Side::Buy, Price::fromTicks(100), Quantity{1});
    risk.onResting(ClientId{1}, Side::Buy, Price::fromTicks(99), Quantity{1});
    EXPECT_EQ(risk.openOrders(ClientId{1}), 2u);
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 98, 1)), Decision::TooManyOpenOrders);
    // Cancel frees a slot.
    risk.onCancel(ClientId{1}, Side::Buy, Price::fromTicks(99), Quantity{1});
    EXPECT_EQ(risk.check(ord(1, Side::Buy, 98, 1)), Decision::Accept);
}

TEST(RiskEngine, FillReleasesRestingExposure) {
    r::RiskEngine risk;
    Limits l;
    l.maxOpenNotionalTicks = 1000;
    risk.registerAccount(ClientId{1}, l);
    risk.onResting(ClientId{1}, Side::Buy, Price::fromTicks(100), Quantity{10});  // 1000 used
    EXPECT_EQ(risk.openNotional(ClientId{1}), 1000);
    risk.onFill(ClientId{1}, Side::Buy, Price::fromTicks(100), Quantity{10});     // released
    EXPECT_EQ(risk.openNotional(ClientId{1}), 0);
    EXPECT_EQ(risk.position(ClientId{1}), 10);
}
