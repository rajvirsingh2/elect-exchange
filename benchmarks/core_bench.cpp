// ======================================================================
//  benchmarks/core_bench.cpp
//  Micro-benchmark loop for the core primitives. Real engine benchmarks
//  (order-book insert/match) land in later phases.
//
//  Run:  cmake --preset bench && cmake --build --preset bench
//        ./build/bench/bin/core_bench --benchmark_min_time=1s
// ======================================================================
#include "exchange/core/mpmc_ring.hpp"
#include "exchange/core/spsc_ring.hpp"
#include "exchange/core/types.hpp"

#include <benchmark/benchmark.h>

#include <cstdint>

namespace ex = exchange::core;

static void BM_PriceCompare(benchmark::State& state) {
    auto a = ex::Price::fromTicks(1'000'000);
    auto b = ex::Price::fromTicks(1'000'001);
    for (auto _ : state) {
        benchmark::DoNotOptimize(a < b);
        benchmark::ClobberMemory();
    }
}
BENCHMARK(BM_PriceCompare);

static void BM_QuantityDecrement(benchmark::State& state) {
    for (auto _ : state) {
        ex::Quantity q{1'000};
        q -= ex::Quantity{1};
        benchmark::DoNotOptimize(q);
    }
}
BENCHMARK(BM_QuantityDecrement);

// Single-threaded round-trip: push then pop on the same core. Measures the
// raw enqueue/dequeue cost (no coherence traffic). The cross-core number is
// what matters in production; this is the floor.
static void BM_SpscRoundTrip(benchmark::State& state) {
    ex::SpscRing<std::uint64_t, 1024> ring;
    std::uint64_t v = 0;
    for (auto _ : state) {
        benchmark::DoNotOptimize(ring.push(42));
        benchmark::DoNotOptimize(ring.pop(v));
        benchmark::ClobberMemory();
    }
}
BENCHMARK(BM_SpscRoundTrip);

// Single-thread MPMC round-trip: the uncontended floor (CAS with no
// contention). The contended multi-thread number is the real one.
static void BM_MpmcRoundTrip(benchmark::State& state) {
    ex::MpmcRing<std::uint64_t, 1024> ring;
    std::uint64_t v = 0;
    for (auto _ : state) {
        benchmark::DoNotOptimize(ring.push(42));
        benchmark::DoNotOptimize(ring.pop(v));
        benchmark::ClobberMemory();
    }
}
BENCHMARK(BM_MpmcRoundTrip);
