---
title: "Matching Engine"
type: component
component: matching
tags: [component, matching, status/active, phase/2, perf/latency, perf/cache]
status: active
owner: Rajvir
latency_budget_ns: 300
updated: 2026-06-21
depends_on: ["[[SPSC-Ring]]", "[[Risk-Engine]]"]
---

# Matching Engine

## Responsibility
Owns the order book for each symbol and applies **price-time priority**. Takes
validated orders, produces trades and book deltas. Does NOT do risk, I/O, or
networking.

## Public interface (implemented)
```cpp
template <std::size_t NumLevels, std::size_t MaxOrders>
class OrderBook {
  explicit OrderBook(Price floorPrice) noexcept;     // band [floor, floor+NumLevels)
  template<class TradeSink>
  AddResult addLimit(const NewOrder&, TradeSink&&) noexcept;  // match then rest
  bool      cancel(OrderId) noexcept;                // O(1)
  Price     bestBid() const noexcept;                // invalid() if none
  Price     bestAsk() const noexcept;
  Quantity  qtyAt(Side, Price) const noexcept;
};
```
`TradeSink` is a callback invoked per execution → on the hot path it pushes
straight into an [[SPSC-Ring]]; tests pass a vector-collector.

## Data structures & memory layout (implemented — see ADR-0003)
- Per-side **contiguous array** of price levels indexed by `(price - floor)` →
  O(1) best-price and arbitrary-level access, branch-free.
- Each level is an **intrusive FIFO** (head/tail slot indices) → time priority.
- Orders in a **pre-allocated pool** with a free-list → zero hot-path alloc.
- Best-bid/ask cached as level indices; advanced on depletion.
- `id -> slot` map for O(1) cancel.

## Concurrency model
- One thread per symbol shard; book is thread-local → no locks inside.
- Cross-thread handoff (MD, event log) via [[SPSC-Ring]] (lock-free SPSC).

## Invariants (all under test)
- [x] Resting book never crosses (best bid < best ask).
- [x] Time priority preserved within a price level (FIFO).
- [x] Filled/cancelled orders removed from the pool deterministically.
- [x] Execution at resting maker's price (taker price improvement).

## Test status (TDD — 12 tests green)
- [x] Aggressive limit fully fills against multiple resting levels.
- [x] Price-then-time priority across levels.
- [x] Partial taker rests remainder at correct level / FIFO position.
- [x] Partial maker fill keeps maker at front.
- [x] Cancel returns remaining + recomputes best.
- [x] Sell-side symmetry; reject paths (price band, dup id, pool full).

## Latency budget
Target p50/p99: 150 / 300 ns per match op. See [[Latency-Log]].

## Next optimizations (tracked in ADR-0003)
- Replace linear best-index advance with a bitset + `ctzll` summary.
- Replace `unordered_map` id→slot with a dense array (own id allocation).
- Self-trade prevention hook (currently upstream in risk).

## Links
- ADRs: [[ADR-0001-fixed-point-price]], [[ADR-0003-orderbook-array-of-levels]]
- Schema: [[Events]] (`TRADE_EXECUTED`)
- Diagram: [[System-Overview]], [[Order-Lifecycle-Sequence]]
