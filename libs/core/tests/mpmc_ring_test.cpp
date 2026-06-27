// ======================================================================
//  libs/core/tests/mpmc_ring_test.cpp
//  Bounded MPMC queue: single-thread invariants, then the real proof —
//  many producers / many consumers with no loss, no duplication, and no
//  corruption (every value enqueued is dequeued exactly once).
// ======================================================================
#include "exchange/core/mpmc_ring.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

namespace ex = exchange::core;

static_assert(ex::MpmcRing<int, 8>::capacity() == 8);

TEST(MpmcRing, SingleThreadFifoFullEmpty) {
    ex::MpmcRing<int, 4> r;
    int out = -1;
    EXPECT_FALSE(r.pop(out));            // empty
    EXPECT_TRUE(r.push(1));
    EXPECT_TRUE(r.push(2));
    EXPECT_TRUE(r.push(3));
    EXPECT_TRUE(r.push(4));
    EXPECT_FALSE(r.push(5));             // full (all 4 slots usable)
    for (int expect : {1, 2, 3, 4}) {
        ASSERT_TRUE(r.pop(out));
        EXPECT_EQ(out, expect);          // FIFO
    }
    EXPECT_FALSE(r.pop(out));
}

// N producers each push a disjoint range; one consumer must see every value
// exactly once.
TEST(MpmcRing, MultiProducerSingleConsumerNoLossNoDup) {
    constexpr int kProducers = 4;
    constexpr int kPerProd   = 50'000;
    constexpr int kTotal     = kProducers * kPerProd;
    ex::MpmcRing<std::uint32_t, 1024> ring;

    std::vector<std::atomic<int>> seen(kTotal);
    for (auto& s : seen) s.store(0, std::memory_order_relaxed);

    std::vector<std::thread> producers;
    for (int p = 0; p < kProducers; ++p) {
        producers.emplace_back([&, p] {
            for (int i = 0; i < kPerProd; ++i) {
                const std::uint32_t v = static_cast<std::uint32_t>(p * kPerProd + i);
                while (!ring.push(v)) { /* full: spin */ }
            }
        });
    }

    std::atomic<bool> producersDone{false};
    int consumed = 0;
    std::thread consumer([&] {
        std::uint32_t v = 0;
        while (consumed < kTotal) {
            if (ring.pop(v)) {
                seen[v].fetch_add(1, std::memory_order_relaxed);
                ++consumed;
            }
        }
    });

    for (auto& t : producers) t.join();
    producersDone.store(true);
    consumer.join();

    EXPECT_EQ(consumed, kTotal);
    int wrong = 0;
    for (auto& s : seen) {
        if (s.load(std::memory_order_relaxed) != 1) ++wrong;
    }
    EXPECT_EQ(wrong, 0);   // every value seen exactly once
}

// N producers and M consumers: count conservation + exactly-once delivery.
TEST(MpmcRing, MultiProducerMultiConsumerConservesEveryValue) {
    constexpr int kProducers = 4;
    constexpr int kConsumers = 4;
    constexpr int kPerProd   = 25'000;
    constexpr int kTotal     = kProducers * kPerProd;
    ex::MpmcRing<std::uint32_t, 1024> ring;

    std::vector<std::atomic<int>> seen(kTotal);
    for (auto& s : seen) s.store(0, std::memory_order_relaxed);

    std::vector<std::thread> producers;
    for (int p = 0; p < kProducers; ++p) {
        producers.emplace_back([&, p] {
            for (int i = 0; i < kPerProd; ++i) {
                const std::uint32_t v = static_cast<std::uint32_t>(p * kPerProd + i);
                while (!ring.push(v)) {}
            }
        });
    }

    std::atomic<int>  consumed{0};
    std::vector<std::thread> consumers;
    for (int c = 0; c < kConsumers; ++c) {
        consumers.emplace_back([&] {
            std::uint32_t v = 0;
            while (consumed.load(std::memory_order_relaxed) < kTotal) {
                if (ring.pop(v)) {
                    seen[v].fetch_add(1, std::memory_order_relaxed);
                    consumed.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }

    for (auto& t : producers) t.join();
    for (auto& t : consumers) t.join();

    EXPECT_EQ(consumed.load(), kTotal);
    int wrong = 0;
    for (auto& s : seen) {
        if (s.load(std::memory_order_relaxed) != 1) ++wrong;
    }
    EXPECT_EQ(wrong, 0);
}
