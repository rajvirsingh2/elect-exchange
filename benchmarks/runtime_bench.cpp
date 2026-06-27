// ======================================================================
//  benchmarks/runtime_bench.cpp
//  Order throughput through the full submit path via the matching worker's
//  SpscRings (single-threaded step loop). Build with the `bench` preset.
// ======================================================================
#include "exchange/runtime/matching_worker.hpp"
#include "exchange/engine/engine.hpp"

#include <benchmark/benchmark.h>

#include <cstdint>

namespace rt = exchange::runtime;
namespace gw = exchange::gateway;
using Worker = rt::MatchingWorker<exchange::engine::Engine<1024, 8192>, 1024>;

static gw::WireRequest buy(std::uint64_t id) {
    gw::WireRequest r{};
    r.type = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
    r.orderId = id; r.clientId = 2; r.side = 0; r.priceTicks = 10'100; r.qty = 1;
    return r;
}

static void BM_WorkerSubmitThroughRing(benchmark::State& state) {
    auto w = std::make_unique<Worker>(exchange::core::Price::fromTicks(10'000));
    w->engine().registerAccount(exchange::core::ClientId{1}, exchange::risk::Limits{});
    w->engine().registerAccount(exchange::core::ClientId{2}, exchange::risk::Limits{});
    // Deep resting ask to fill against.
    gw::WireRequest ask{};
    ask.type = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
    ask.orderId = 1; ask.clientId = 1; ask.side = 1; ask.priceTicks = 10'100;
    ask.qty = 1'000'000'000ull;
    w->inbound().push(rt::Inbound{0, ask});
    w->step();
    rt::Outbound drain{};
    w->replies().pop(drain);

    std::uint64_t id = 2;
    for (auto _ : state) {
        w->inbound().push(rt::Inbound{id, buy(id)});
        w->step();
        rt::Outbound o{};
        benchmark::DoNotOptimize(w->replies().pop(o));
        ++id;
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_WorkerSubmitThroughRing);
