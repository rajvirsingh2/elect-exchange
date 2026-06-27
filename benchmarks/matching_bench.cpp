// ======================================================================
//  benchmarks/matching_bench.cpp
//  Order-book hot-path micro-benchmarks. Build with the `bench` preset.
// ======================================================================
#include "exchange/matching/order_book.hpp"

#include <benchmark/benchmark.h>

#include <cstdint>
#include <memory>

namespace m = exchange::matching;
using Book = m::OrderBook<4096, 512>;

namespace {
struct NullSink {
    void operator()(const m::Trade&) const noexcept {}
};
}  // namespace

// Rest an order then cancel it: isolates the post + intrusive-unlink +
// id->slot map cost (the documented optimization target).
static void BM_RestThenCancel(benchmark::State& state) {
    Book book{m::Price::fromTicks(0)};
    NullSink sink;
    std::uint64_t id = 1;
    for (auto _ : state) {
        const auto oid = m::OrderId{id};
        book.addLimit(m::NewOrder{oid, m::ClientId{1}, m::Side::Buy,
                                  m::Price::fromTicks(100), m::Quantity{1}}, sink);
        benchmark::DoNotOptimize(book.cancel(oid));
        ++id;
    }
}
BENCHMARK(BM_RestThenCancel);

// Rest an ask then fully cross it with a marketable buy: measures the
// match path (drain level + free maker) end to end.
static void BM_RestAskThenCross(benchmark::State& state) {
    Book book{m::Price::fromTicks(0)};
    NullSink sink;
    std::uint64_t id = 1;
    for (auto _ : state) {
        book.addLimit(m::NewOrder{m::OrderId{id}, m::ClientId{1}, m::Side::Sell,
                                  m::Price::fromTicks(100), m::Quantity{1}}, sink);
        book.addLimit(m::NewOrder{m::OrderId{id + 1}, m::ClientId{2}, m::Side::Buy,
                                  m::Price::fromTicks(100), m::Quantity{1}}, sink);
        id += 2;
    }
    benchmark::DoNotOptimize(book.empty());
}
BENCHMARK(BM_RestAskThenCross);

// Sparse best-advance: two bids far apart; cancel the higher each iteration so
// the best must jump across a wide gap. Stresses the bitmask summary path
// (O(N/64) words) vs the old O(N) linear scan.
static void BM_SparseBestAdvance(benchmark::State& state) {
    using WideBook = m::OrderBook<4096, 256>;
    auto book = std::make_unique<WideBook>(m::Price::fromTicks(0));
    NullSink sink;
    std::uint64_t id = 1;
    for (auto _ : state) {
        // low bid far below, high bid near the top of the band
        book->addLimit(m::NewOrder{m::OrderId{id}, m::ClientId{1}, m::Side::Buy,
                                   m::Price::fromTicks(1), m::Quantity{1}}, sink);
        book->addLimit(m::NewOrder{m::OrderId{id + 1}, m::ClientId{1}, m::Side::Buy,
                                   m::Price::fromTicks(4000), m::Quantity{1}}, sink);
        benchmark::DoNotOptimize(book->cancel(m::OrderId{id + 1}));  // forces advance
        book->cancel(m::OrderId{id});                                // reset
        id += 2;
    }
}
BENCHMARK(BM_SparseBestAdvance);
