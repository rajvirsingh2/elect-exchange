// ======================================================================
//  libs/runtime/tests/sharded_matcher_test.cpp
//  Multi-symbol sharding: routing correctness, then N shards matching
//  their own symbol's flow concurrently on N threads with isolated state.
// ======================================================================
#include "exchange/runtime/sharded_matcher.hpp"

#include "exchange/engine/engine.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

namespace rt = exchange::runtime;
namespace gw = exchange::gateway;
namespace eng = exchange::engine;
using exchange::core::ClientId;
using exchange::core::Price;

using ShEngine = eng::Engine<512, 2048>;
using Sharded  = rt::ShardedMatcher<ShEngine, 1024, 4>;

namespace {
gw::WireRequest order(std::uint64_t id, std::uint32_t symbol, std::uint64_t client,
                      std::uint8_t side, std::int64_t px, std::uint64_t qty) {
    gw::WireRequest r{};
    r.type = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
    r.version = 1; r.symbol = symbol; r.orderId = id; r.clientId = client;
    r.side = side; r.priceTicks = px; r.qty = qty;
    return r;
}
}  // namespace

TEST(ShardedMatcher, SymbolRoutingMapping) {
    EXPECT_EQ(Sharded::numShards(), 4u);
    EXPECT_EQ(Sharded::shardFor(0), 0u);
    EXPECT_EQ(Sharded::shardFor(5), 1u);
    EXPECT_EQ(Sharded::shardFor(10), 2u);
    EXPECT_EQ(Sharded::shardFor(255), 3u);   // 255 % 4
}

TEST(ShardedMatcher, RoutesOrderToCorrectShardInbound) {
    auto sh = std::make_unique<Sharded>(Price::fromTicks(10'000));
    // symbol 6 -> shard 2; nothing should land in other shards' inbound.
    ASSERT_TRUE(sh->route(/*conn=*/1, order(1, /*symbol=*/6, 1, 0, 10'100, 1)));
    rt::Inbound got{};
    EXPECT_FALSE(sh->shardAt(0).inbound().pop(got));
    EXPECT_FALSE(sh->shardAt(1).inbound().pop(got));
    ASSERT_TRUE(sh->shardAt(2).inbound().pop(got));     // landed here
    EXPECT_EQ(got.req.orderId, 1u);
    EXPECT_FALSE(sh->shardAt(3).inbound().pop(got));
}

// Four symbols, four shards, all matching in parallel. Each symbol's total
// buy qty equals its resting ask qty -> per-shard volume is deterministic,
// and shards never touch each other's state.
TEST(ShardedMatcher, ParallelMatchingAcrossShardsIsIsolated) {
    constexpr std::uint64_t kPerSym = 500;
    auto sh = std::make_unique<Sharded>(Price::fromTicks(10'000));
    sh->registerAccount(ClientId{1}, exchange::risk::Limits{});   // seller
    sh->registerAccount(ClientId{2}, exchange::risk::Limits{});   // buyer

    std::atomic<bool> stop{false};
    std::vector<std::thread> workers;
    for (std::size_t i = 0; i < Sharded::numShards(); ++i) {
        workers.emplace_back([&, i] { sh->runShard(i, stop, /*pinCore=*/-1); });
    }

    // Symbols 0..3 map to shards 0..3. Seed each with a resting ask, then buys.
    for (std::uint32_t sym = 0; sym < 4; ++sym) {
        while (!sh->route(sym, order(1 + sym * 100000ull, sym, 1, /*sell*/ 1,
                                     10'100, kPerSym))) rt::cpuRelax();
        for (std::uint64_t i = 0; i < kPerSym; ++i) {
            const auto req = order(2 + sym * 100000ull + i, sym, 2, /*buy*/ 0, 10'100, 1);
            while (!sh->route(sym, req)) rt::cpuRelax();
        }
    }

    // Collect all replies (1 ack + kPerSym per symbol) across shards.
    std::array<std::uint64_t, 4> got{};
    bool done = false;
    while (!done) {
        done = true;
        for (std::size_t s = 0; s < 4; ++s) {
            rt::Outbound o{};
            while (sh->shardAt(s).replies().pop(o)) {
                if (o.len == sizeof(gw::WireResponse)) ++got[s];   // count only acks
            }
            if (got[s] < kPerSym + 1) done = false;
        }
    }

    stop.store(true);
    for (auto& t : workers) t.join();

    // Each shard matched exactly its own symbol's volume; state is isolated.
    for (std::size_t s = 0; s < 4; ++s) {
        EXPECT_EQ(got[s], kPerSym + 1);
        EXPECT_EQ(sh->shardAt(s).engine().marketData().totalVolume(), kPerSym);
        EXPECT_EQ(sh->shardAt(s).engine().risk().position(ClientId{2}),
                  static_cast<std::int64_t>(kPerSym));
        EXPECT_TRUE(sh->shardAt(s).engine().book().empty());
    }
}
