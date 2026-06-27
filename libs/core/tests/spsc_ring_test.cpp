// ======================================================================
//  libs/core/tests/spsc_ring_test.cpp
//  TDD contract for the SPSC ring: capacity/emptiness invariants, FIFO
//  ordering across wrap, and a concurrent producer/consumer stress test
//  that would surface memory-ordering bugs (run under TSan in the dev preset).
// ======================================================================
#include "exchange/core/spsc_ring.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <thread>
#include <vector>

namespace ex = exchange::core;

// --- Compile-time guarantees ------------------------------------------
static_assert(ex::SpscRing<int, 8>::capacity() == 8);

// --- Single-threaded invariants ---------------------------------------
TEST(SpscRing, StartsEmpty) {
    ex::SpscRing<int, 4> r;
    int out = -1;
    EXPECT_TRUE(r.empty());
    EXPECT_EQ(r.size(), 0u);
    EXPECT_FALSE(r.pop(out));   // pop on empty fails, leaves out untouched
    EXPECT_EQ(out, -1);
}

TEST(SpscRing, PushThenPopReturnsValue) {
    ex::SpscRing<int, 4> r;
    ASSERT_TRUE(r.push(42));
    EXPECT_EQ(r.size(), 1u);
    int out = 0;
    ASSERT_TRUE(r.pop(out));
    EXPECT_EQ(out, 42);
    EXPECT_TRUE(r.empty());
}

TEST(SpscRing, FillsToFullCapacityNoSacrificedSlot) {
    ex::SpscRing<int, 4> r;
    EXPECT_TRUE(r.push(1));
    EXPECT_TRUE(r.push(2));
    EXPECT_TRUE(r.push(3));
    EXPECT_TRUE(r.push(4));         // all 4 slots usable
    EXPECT_TRUE(r.full());
    EXPECT_EQ(r.size(), 4u);
    EXPECT_FALSE(r.push(5));        // push on full fails, no overwrite
}

TEST(SpscRing, FreesSlotAfterPop) {
    ex::SpscRing<int, 2> r;
    ASSERT_TRUE(r.push(1));
    ASSERT_TRUE(r.push(2));
    EXPECT_FALSE(r.push(3));
    int out = 0;
    ASSERT_TRUE(r.pop(out));
    EXPECT_EQ(out, 1);
    EXPECT_TRUE(r.push(3));         // slot freed by the pop
}

TEST(SpscRing, FifoOrderAcrossWrap) {
    ex::SpscRing<int, 4> r;
    int out = 0;
    // Interleave so the indices wrap several times past Capacity.
    for (int i = 0; i < 1000; ++i) {
        ASSERT_TRUE(r.push(i));
        ASSERT_TRUE(r.pop(out));
        EXPECT_EQ(out, i);          // strict FIFO, value preserved through wrap
    }
    EXPECT_TRUE(r.empty());
}

TEST(SpscRing, EmplaceForwardsConstructorArgs) {
    struct Pod { int a; int b; };
    ex::SpscRing<Pod, 4> r;
    ASSERT_TRUE(r.emplace(7, 9));
    Pod out{};
    ASSERT_TRUE(r.pop(out));
    EXPECT_EQ(out.a, 7);
    EXPECT_EQ(out.b, 9);
}

// --- Concurrency: the real test --------------------------------------
// One producer, one consumer, 1M items. Consumer asserts strict ascending
// sequence -> any lost/duplicated/reordered item (a memory-ordering bug)
// fails the test. Producer/consumer spin on a bounded ring (backpressure).
TEST(SpscRing, ConcurrentProducerConsumerPreservesSequence) {
    constexpr std::uint64_t kItems = 1'000'000;
    ex::SpscRing<std::uint64_t, 1024> ring;

    std::thread producer([&] {
        for (std::uint64_t i = 0; i < kItems; ++i) {
            while (!ring.push(i)) {
                // ring full: busy-wait (mirrors hot-path backpressure)
            }
        }
    });

    std::uint64_t expected = 0;
    std::thread consumer([&] {
        std::uint64_t v = 0;
        while (expected < kItems) {
            if (ring.pop(v)) {
                ASSERT_EQ(v, expected);   // gap-free, in order
                ++expected;
            }
        }
    });

    producer.join();
    consumer.join();
    EXPECT_EQ(expected, kItems);
    EXPECT_TRUE(ring.empty());
}
