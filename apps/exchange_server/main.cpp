// ======================================================================
//  apps/exchange_server/main.cpp
//  In-process demo driver. Wires the Engine (risk -> book -> log + MD) and
//  feeds it a small order flow, then prints L1/VWAP and the event count.
//  The real gateway (epoll TCP) replaces this feeder in a later phase; the
//  Engine and its rings stay exactly the same.
// ======================================================================
#include "exchange/engine/engine.hpp"

#include <cstdint>
#include <cstdio>

namespace eng = exchange::engine;
using exchange::core::ClientId;
using exchange::core::OrderId;
using exchange::core::Price;
using exchange::core::Quantity;
using exchange::core::Side;
using exchange::matching::NewOrder;

namespace {
NewOrder ord(std::uint64_t id, std::uint64_t client, Side s, std::int64_t px,
             std::uint64_t qty) {
    return NewOrder{OrderId{id}, ClientId{client}, s, Price::fromTicks(px), Quantity{qty}};
}
}  // namespace

int main() {
    eng::Engine<1024, 4096> engine{Price::fromTicks(10000)};
    engine.registerAccount(ClientId{1}, exchange::risk::Limits{});
    engine.registerAccount(ClientId{2}, exchange::risk::Limits{});

    std::uint64_t ts = 1;
    engine.submit(ord(1, 1, Side::Sell, 10'100, 50), ts++);  // ask 1.01 x50
    engine.submit(ord(2, 1, Side::Sell, 10'200, 30), ts++);  // ask 1.02 x30
    engine.submit(ord(3, 2, Side::Buy, 10'000, 40), ts++);   // bid 1.00 x40 (rests)
    engine.submit(ord(4, 2, Side::Buy, 10'150, 60), ts++);   // crosses 1.01, rests rest

    auto& md = engine.marketData();
    std::printf("=== Elect Exchange — demo run ===\n");
    std::printf("best bid : %.4f x %llu\n", md.bestBid().toDouble(),
                static_cast<unsigned long long>(md.bestBidQty().value()));
    std::printf("best ask : %.4f x %llu\n", md.bestAsk().toDouble(),
                static_cast<unsigned long long>(md.bestAskQty().value()));
    std::printf("last px  : %.4f x %llu\n", md.lastTrade().price.toDouble(),
                static_cast<unsigned long long>(md.lastTrade().qty.value()));
    std::printf("volume   : %llu\n", static_cast<unsigned long long>(md.totalVolume()));
    std::printf("VWAP     : %.6f\n", md.vwap());
    std::printf("client1 pos: %lld   client2 pos: %lld\n",
                static_cast<long long>(engine.risk().position(ClientId{1})),
                static_cast<long long>(engine.risk().position(ClientId{2})));

    std::size_t records = 0;
    engine.log().replay([&](const exchange::persistence::EventHeader&,
                            std::span<const std::byte>) { ++records; });
    std::printf("event log records: %zu (replayable)\n", records);
    return 0;
}
