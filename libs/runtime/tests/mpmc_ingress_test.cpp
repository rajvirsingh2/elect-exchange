// ======================================================================
//  libs/runtime/tests/mpmc_ingress_test.cpp
//  Multi-gateway fan-in: several producer threads push orders onto ONE
//  matcher thread through the MPMC inbound ring. The final engine state is
//  deterministic regardless of interleaving, because total buy quantity
//  equals the resting ask quantity -> everything crosses either way.
// ======================================================================
#include "exchange/runtime/matching_worker.hpp"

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

using TestEngine = eng::Engine<1024, 8192>;
using Worker     = rt::MpmcMatchingWorker<TestEngine, 4096>;

namespace {
gw::WireRequest newOrder(std::uint64_t id, std::uint64_t client, std::uint8_t side,
                         std::int64_t px, std::uint64_t qty) {
    gw::WireRequest r{};
    r.type = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
    r.version = 1; r.orderId = id; r.clientId = client;
    r.side = side; r.priceTicks = px; r.qty = qty;
    return r;
}
}  // namespace

TEST(MpmcIngress, ManyGatewaysFanIntoOneMatcher) {
    constexpr int           kGateways = 4;
    constexpr std::uint64_t kPerGw    = 1000;
    constexpr std::uint64_t kBuys     = kGateways * kPerGw;   // 4000

    auto w = std::make_unique<Worker>(Price::fromTicks(10'000));
    w->engine().registerAccount(ClientId{1}, exchange::risk::Limits{});   // seller
    w->engine().registerAccount(ClientId{2}, exchange::risk::Limits{});   // buyers

    std::atomic<bool> stop{false};
    std::thread matcher([&] { w->runUntilStopped(stop, /*pinCore=*/-1); });

    // Resting ask big enough to absorb every buy (id 1, pushed by main).
    while (!w->inbound().push(rt::Inbound{0, newOrder(1, 1, /*sell*/ 1, 10'100, kBuys)})) {
        rt::cpuRelax();
    }

    // kGateways producer threads, each with a disjoint order-id range.
    std::vector<std::thread> gateways;
    for (int g = 0; g < kGateways; ++g) {
        gateways.emplace_back([&, g] {
            const std::uint64_t base = 2 + static_cast<std::uint64_t>(g) * kPerGw;
            for (std::uint64_t i = 0; i < kPerGw; ++i) {
                const auto req = newOrder(base + i, 2, /*buy*/ 0, 10'100, 1);
                while (!w->inbound().push(rt::Inbound{static_cast<std::uint64_t>(g), req})) {
                    rt::cpuRelax();
                }
            }
        });
    }

    // Main drains replies (single consumer here) until all are collected.
    std::uint64_t got = 0;
    while (got < kBuys + 1) {
        rt::Outbound o{};
        if (w->replies().pop(o) && o.len == sizeof(gw::WireResponse)) ++got;
    }

    for (auto& t : gateways) t.join();
    stop.store(true);
    matcher.join();

    EXPECT_EQ(got, kBuys + 1);
    // Deterministic: total buy qty == ask qty -> full cross regardless of order.
    EXPECT_EQ(w->engine().marketData().totalVolume(), kBuys);
    EXPECT_EQ(w->engine().risk().position(ClientId{2}), static_cast<std::int64_t>(kBuys));
    EXPECT_EQ(w->engine().risk().position(ClientId{1}), -static_cast<std::int64_t>(kBuys));
    EXPECT_TRUE(w->engine().book().empty());   // everything matched
}
