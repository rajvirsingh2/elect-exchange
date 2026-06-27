// ======================================================================
//  libs/core/tests/types_test.cpp
//  First TDD slice: lock down the invariants of Price / Quantity / Side.
//  These tests are the contract the rest of the engine builds against.
// ======================================================================
#include "exchange/core/types.hpp"

#include <gtest/gtest.h>

#include <type_traits>

namespace ex = exchange::core;

// --- Compile-time guarantees (zero runtime cost) ----------------------
// The hot path requires these types to be trivially copyable (memcpy-able
// into ring buffers / event logs) and small. Assert it at compile time.
static_assert(std::is_trivially_copyable_v<ex::Price>);
static_assert(std::is_trivially_copyable_v<ex::Quantity>);
static_assert(sizeof(ex::Price) == 8, "Price must stay 8 bytes");
static_assert(sizeof(ex::Quantity) == 8, "Quantity must stay 8 bytes");

// Price comparisons must be usable in constant expressions (engine keys).
static_assert(ex::Price::fromTicks(100) < ex::Price::fromTicks(101));
static_assert(ex::opposite(ex::Side::Buy) == ex::Side::Sell);

// --- Price ------------------------------------------------------------
TEST(Price, DefaultIsZeroAndValid) {
    constexpr ex::Price p{};
    EXPECT_EQ(p.ticks(), 0);
    EXPECT_TRUE(p.isValid());
}

TEST(Price, FromDoubleRoundsToNearestTick) {
    // 100.0001 -> 1000001 ticks at scale 1e4.
    EXPECT_EQ(ex::Price::fromDouble(100.0001).ticks(), 1'000'001);
    // Round-half-up on the boundary.
    EXPECT_EQ(ex::Price::fromDouble(0.00005).ticks(), 1);
}

TEST(Price, TotalOrderingForPriceTimePriority) {
    constexpr auto a = ex::Price::fromTicks(500);
    constexpr auto b = ex::Price::fromTicks(750);
    EXPECT_LT(a, b);
    EXPECT_GT(b, a);
    EXPECT_EQ(a, ex::Price::fromTicks(500));
    EXPECT_NE(a, b);
}

TEST(Price, InvalidSentinelIsDistinguishable) {
    constexpr auto bad = ex::Price::invalid();
    EXPECT_FALSE(bad.isValid());
    EXPECT_TRUE(ex::Price::fromTicks(0).isValid());
}

// --- Quantity ---------------------------------------------------------
TEST(Quantity, ArithmeticAndZeroDetection) {
    ex::Quantity q{100};
    q -= ex::Quantity{40};
    EXPECT_EQ(q.value(), 60u);
    EXPECT_FALSE(q.isZero());
    q -= ex::Quantity{60};
    EXPECT_TRUE(q.isZero());
}

TEST(Quantity, FreeOperators) {
    EXPECT_EQ((ex::Quantity{10} + ex::Quantity{5}).value(), 15u);
    EXPECT_EQ((ex::Quantity{10} - ex::Quantity{5}).value(), 5u);
}

// --- Side -------------------------------------------------------------
TEST(Side, OppositeIsInvolution) {
    EXPECT_EQ(ex::opposite(ex::opposite(ex::Side::Buy)), ex::Side::Buy);
    EXPECT_EQ(ex::opposite(ex::Side::Sell), ex::Side::Buy);
}
