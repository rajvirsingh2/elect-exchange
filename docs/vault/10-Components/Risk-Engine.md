---
title: "Risk Engine"
type: component
component: risk
tags: [component, risk, status/active, phase/4, perf/latency]
status: active
owner: Rajvir
latency_budget_ns: 100
updated: 2026-06-21
depends_on: ["[[Matching-Engine]]"]
---

# Risk Engine

## Responsibility
The inline, O(1) pre-trade gate. Every order is checked here before the book;
a reject short-circuits the pipeline. Owns per-account risk state (position,
exposure, open-order count). Does NOT own the book; STP lives in the matcher
(see [[ADR-0005-risk-gate-and-stp]]).

## Public interface (implemented)
```cpp
class RiskEngine {
  void     registerAccount(ClientId, const Limits&);
  Decision check(const NewOrder&) const noexcept;   // pure, O(1)
  void     onResting(ClientId, Side, Price, Quantity);  // +open order, +exposure
  void     onFill(ClientId, Side, Price, Quantity);     // +/- position, -exposure
  void     onCancel(ClientId, Side, Price, Quantity);   // -open order, -exposure
  std::int64_t position(ClientId) const;  // + observers
};
```

## Checks (all O(1), conservative — assume full fill AND rest)
- Validity: qty > 0, price valid and positive.
- Max order size (`maxOrderQty`).
- Net position vs `maxLong` / `maxShort` (projected).
- Credit: open notional + this order's `price*qty` vs `maxOpenNotionalTicks`.
- Open-order rate (`maxOpenOrders`).
- Unknown account → reject.

## Self-trade prevention
Enforced in the matcher per maker via `OrderBook::setSelfTradePolicy` —
`None` / `CancelResting` / `CancelAggressor`. Exact and O(1) at the dequeue
point; see [[Matching-Engine]] and [[ADR-0005-risk-gate-and-stp]].

## Test status (TDD — 10 risk + 5 STP, all green)
- [x] Each limit dimension (size, long, short, credit, rate) + accept path.
- [x] Lifecycle state: fill moves position, releases exposure; cancel frees slot.
- [x] STP: each policy, different-client pass-through, skip-own-then-match.

## Latency budget
Target ≤ 100 ns per check. See [[Latency-Log]].

## Next steps
- int128 / scaled notional to remove `price*qty` overflow risk.
- Decrement-and-cancel STP variant; per-symbol position limits.

## Links
- ADR: [[ADR-0005-risk-gate-and-stp]]
- Downstream: [[Matching-Engine]]
- Diagram: [[System-Overview]], [[Order-Lifecycle-Sequence]]
