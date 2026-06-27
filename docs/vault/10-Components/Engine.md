---
title: "Engine (Orchestrator)"
type: component
component: engine
tags: [component, engine, status/active, phase/6, concurrency]
status: active
owner: Rajvir
updated: 2026-06-21
depends_on: ["[[Risk-Engine]]", "[[Matching-Engine]]", "[[Persistence]]", "[[Market-Data-Publisher]]", "[[SPSC-Ring]]"]
---

# Engine (Orchestrator)

## Responsibility
Compose the per-order flow for one symbol shard: risk gate → order book
(match + STP) → event log + market data. Single-threaded; in production pinned
to one isolated core. The seam where the pipeline becomes concrete.

## Public interface (implemented)
```cpp
template <std::size_t NumLevels, std::size_t MaxOrders>
class Engine {
  void registerAccount(ClientId, const risk::Limits&);
  void setSelfTradePolicy(SelfTradePolicy);
  SubmitResult submit(const NewOrder&, std::uint64_t ts_ns);  // {risk, book}
  bool cancel(OrderId, ClientId, Side, Price, Quantity remaining, ts_ns);
  EventLog& log(); MarketData& marketData(); RiskEngine& risk(); OrderBook& book();
};
```

## Flow per submit (see [[ADR-0007-engine-orchestration]])
1. risk `check` → reject logs `ORDER_REJECTED`, short-circuits.
2. log `NEW_ORDER`.
3. match → sink: `TRADE_EXECUTED` log + MD trade tick + risk position (maker & taker).
4. MD `BookDelta` for touched opposite-side levels (final qty).
5. rest → `ORDER_ACCEPTED` log + `risk.onResting` + MD `BookDelta`.

## Threading seam
Downstream sinks (log, MD) are inline for testability; each becomes an
[[SPSC-Ring]] to a consumer thread in production. Matcher never blocks on them.

## Test status (TDD — 7 end-to-end, all green)
- [x] Risk reject short-circuits before the book.
- [x] Resting order: NEW_ORDER + ACCEPTED logged; MD top-of-book; risk open-order.
- [x] Crossing order: TRADE logged + MD lastTrade/volume + both positions.
- [x] Partial cross updates depth + rests remainder.
- [x] Cancel: logged + MD level removed + risk freed.
- [x] Cold replay recovers the event stream in order.
- [x] Position-limit reject flows through (via realized fills).

## Runnable
`apps/exchange_server` — in-process demo feeding the Engine, prints L1/VWAP and
the replayable event count. Gateway (epoll TCP) replaces the feeder later.

## Next steps
- Move price-band validation into [[Risk-Engine]] (see ADR-0007).
- Internal resting-order table so `cancel(id)` needs no caller coordinates.
- Replace inline sinks with [[SPSC-Ring]]s + pinned consumer threads.

## Links
- ADR: [[ADR-0007-engine-orchestration]]
- Diagram: [[System-Overview]], [[Order-Lifecycle-Sequence]]
