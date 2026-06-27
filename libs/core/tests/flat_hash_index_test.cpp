// ======================================================================
//  libs/core/tests/flat_hash_index_test.cpp
//  Open-addressing index: basics, probe-chain integrity under deletion,
//  and a model-based randomized stress vs an unordered_map oracle — the
//  test that actually exercises backward-shift deletion.
// ======================================================================
#include "exchange/core/flat_hash_index.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <random>
#include <unordered_map>
#include <vector>

namespace ex = exchange::core;

static_assert(ex::FlatHashIndex<16>::capacity() == 16);
static_assert(ex::nextPow2AtLeast(4096) == 4096);
static_assert(ex::nextPow2AtLeast(4097) == 8192);
static_assert(ex::nextPow2AtLeast(1) == 2);

TEST(FlatHashIndex, InsertFindErase) {
    ex::FlatHashIndex<16> m;
    EXPECT_EQ(m.find(42), m.kNil);
    EXPECT_TRUE(m.insert(42, 7));
    EXPECT_EQ(m.find(42), 7u);
    EXPECT_EQ(m.size(), 1u);
    EXPECT_TRUE(m.erase(42));
    EXPECT_EQ(m.find(42), m.kNil);
    EXPECT_TRUE(m.empty());
    EXPECT_FALSE(m.erase(42));   // already gone
}

TEST(FlatHashIndex, UpdateOnDuplicateInsert) {
    ex::FlatHashIndex<16> m;
    EXPECT_TRUE(m.insert(5, 1));
    EXPECT_FALSE(m.insert(5, 2));   // not new
    EXPECT_EQ(m.find(5), 2u);
    EXPECT_EQ(m.size(), 1u);
}

TEST(FlatHashIndex, ManyKeysAllFindableWithProbing) {
    ex::FlatHashIndex<64> m;   // load up to ~30/64
    for (std::uint32_t i = 0; i < 30; ++i) ASSERT_TRUE(m.insert(1000 + i, i));
    for (std::uint32_t i = 0; i < 30; ++i) EXPECT_EQ(m.find(1000 + i), i);
    EXPECT_EQ(m.size(), 30u);
}

TEST(FlatHashIndex, EraseMidChainKeepsOthersFindable) {
    ex::FlatHashIndex<64> m;
    for (std::uint32_t i = 0; i < 20; ++i) ASSERT_TRUE(m.insert(i, i));
    // Erase a scattered subset; survivors must remain findable, gone absent.
    for (std::uint32_t g : {3u, 7u, 8u, 15u}) ASSERT_TRUE(m.erase(g));
    for (std::uint32_t i = 0; i < 20; ++i) {
        const bool gone = (i == 3 || i == 7 || i == 8 || i == 15);
        if (gone) EXPECT_EQ(m.find(i), m.kNil) << i;
        else      EXPECT_EQ(m.find(i), i) << i;
    }
    EXPECT_EQ(m.size(), 16u);
}

TEST(FlatHashIndex, ReinsertAfterErase) {
    ex::FlatHashIndex<16> m;
    m.insert(1, 10); m.insert(2, 20); m.insert(3, 30);
    m.erase(2);
    EXPECT_EQ(m.find(2), m.kNil);
    EXPECT_TRUE(m.insert(2, 99));
    EXPECT_EQ(m.find(2), 99u);
    EXPECT_EQ(m.find(1), 10u);
    EXPECT_EQ(m.find(3), 30u);
}

// The real proof: thousands of random insert/erase ops mirrored against an
// std::unordered_map oracle; every find must agree. Backward-shift bugs show
// up here as a survivor that becomes unfindable after an unrelated erase.
TEST(FlatHashIndex, ModelBasedStressMatchesOracle) {
    constexpr std::size_t kCap = 1024;
    ex::FlatHashIndex<kCap> idx;
    std::unordered_map<std::uint64_t, std::uint32_t> oracle;

    std::mt19937_64 rng(12345);
    std::uniform_int_distribution<std::uint64_t> keyDist(1, 4000);   // collisions guaranteed
    std::uniform_int_distribution<int> op(0, 1);

    for (int step = 0; step < 200'000; ++step) {
        const std::uint64_t key = keyDist(rng);
        // Keep load well under capacity (oracle size < kCap/2).
        if (op(rng) == 0 && oracle.size() < kCap / 2) {
            const auto val = static_cast<std::uint32_t>(step & 0xFFFF);
            const bool isNew = idx.insert(key, val);
            EXPECT_EQ(isNew, oracle.find(key) == oracle.end());
            oracle[key] = val;
        } else {
            const bool had = oracle.erase(key) != 0;
            EXPECT_EQ(idx.erase(key), had);
        }
        // Spot-check a few keys every so often for full agreement.
        if ((step & 0x3FF) == 0) {
            for (std::uint64_t k = 1; k <= 4000; k += 137) {
                const auto it = oracle.find(k);
                if (it == oracle.end()) EXPECT_EQ(idx.find(k), idx.kNil) << k;
                else                    EXPECT_EQ(idx.find(k), it->second) << k;
            }
        }
    }
    EXPECT_EQ(idx.size(), oracle.size());
}
