---
title: "Market Data Publisher"
type: component
component: marketdata
tags: [component, marketdata, status/active, phase/5, perf/lockfree]
status: active
owner: Rajvir
latency_budget_ns: 100
updated: 2026-06-21
depends_on: ["[[SPSC-Ring]]", "[[Matching-Engine]]"]
---

# Market Data Publisher

## Responsibility
Maintain and publish L1 (top of book), L2 (depth), VWAP, and trade ticks from a
delta stream emitted by the matcher. Runs on its own consumer thread fed by an
[[SPSC-Ring]] — never on the matching hot path. Does NOT read the book directly.

## Public interface (implemented)
```cpp
class MarketData {
  void onBookDelta(const BookDelta&);   // {side, price, newTotalQty}; 0 removes
  void onTrade(const TradeTick&);       // {price, qty}
  // L1
  Price bestBid()/bestAsk(); Quantity bestBidQty()/bestAskQty();
  // L2
  std::size_t snapshot(Side, std::span<DepthLevel> out);  // best-first, bounded
  // stats
  double vwap()/vwapTicks(); std::uint64_t totalVolume(); TradeTick lastTrade();
};
```

## Design (see [[ADR-0006-marketdata-view-from-deltas]])
- Independent view: two price-ordered maps (bid/ask) rebuilt from deltas.
- VWAP uses an `__int128` `sum(price*qty)` accumulator → no overflow.
- Depth snapshot is top-N by construction (ordered iteration), bounded by the
  caller's span.

## Test status (TDD — 9 tests green)
- [x] L1 from deltas; best tracks new better levels.
- [x] Level update overwrites qty; zero-qty removes + recomputes best.
- [x] L2 snapshot best-first (bids high→low, asks low→high) + output cap.
- [x] VWAP / volume / last-trade math; large-notional overflow safety.

## Latency budget
Off hot path; target ≤ 100 ns per update. See [[Latency-Log]].

## Next steps
- Wire the matcher to emit `BookDelta` on rest/cancel/fill + `TradeTick` per
  execution, via an [[SPSC-Ring]].
- Rolling/windowed VWAP; bounded array + cached best-N if MD bottlenecks.
- Serialization (FlatBuffers/binary) for UDP/WebSocket fan-out (gateway phase).

## Links
- ADR: [[ADR-0006-marketdata-view-from-deltas]]
- Upstream: [[Matching-Engine]] via [[SPSC-Ring]]
- Diagram: [[System-Overview]], [[Order-Lifecycle-Sequence]]
