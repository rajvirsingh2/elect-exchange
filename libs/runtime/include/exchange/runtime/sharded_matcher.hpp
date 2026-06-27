// ======================================================================
//  exchange/runtime/sharded_matcher.hpp
//  Horizontal scale-out (ADR-0016): one independent matching shard per
//  group of symbols. Each shard is an MpmcMatchingWorker with its own
//  engine/book on its own pinned core, so different instruments match in
//  parallel with zero shared mutable state between books.
//
//  A symbol routes to exactly one shard (`symbol % NumShards`), preserving
//  the single-writer-per-book invariant (ADR-0003) while using N cores.
//  Accounts are registered on every shard (a client may trade any symbol).
// ======================================================================
#pragma once

#include "exchange/core/types.hpp"
#include "exchange/gateway/protocol.hpp"
#include "exchange/risk/risk_engine.hpp"
#include "exchange/runtime/matching_worker.hpp"   // Inbound / Outbound


#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace exchange::runtime {

namespace gw = gateway;

template <typename EngineT, std::size_t RingCapacity, std::size_t NumShards>
class ShardedMatcher {
    static_assert(NumShards >= 1, "need at least one shard");

  public:
    using Worker = MpmcMatchingWorker<EngineT, RingCapacity>;

    explicit ShardedMatcher(core::Price floorPrice) {
        for (auto& s : shards_) {
            s = std::make_unique<Worker>(floorPrice);
        }
    }

    [[nodiscard]] static constexpr std::size_t numShards() noexcept { return NumShards; }
    [[nodiscard]] static constexpr std::size_t shardFor(std::uint32_t symbol) noexcept {
        return symbol % NumShards;
    }

    [[nodiscard]] Worker& worker(std::uint32_t symbol) noexcept {
        return *shards_[shardFor(symbol)];
    }
    [[nodiscard]] Worker& shardAt(std::size_t i) noexcept { return *shards_[i]; }

    // A client may trade any symbol, so its limits live on every shard.
    void registerAccount(core::ClientId c, const risk::Limits& l) {
        for (auto& s : shards_) {
            s->engine().registerAccount(c, l);
        }
    }

    // Gateway-thread side: push a decoded order onto its shard's inbound ring.
    [[nodiscard]] bool route(std::uint64_t conn, const gw::WireRequest& req) {
        return worker(req.symbol).inbound().push(Inbound{conn, req});
    }

    // Run shard `i`'s matching loop (one per thread; pin to a distinct core).
    void runShard(std::size_t i, std::atomic<bool>& stop, int pinCore = -1) {
        shards_[i]->runUntilStopped(stop, pinCore);
    }

  private:
    std::array<std::unique_ptr<Worker>, NumShards> shards_{};
};

}  // namespace exchange::runtime
