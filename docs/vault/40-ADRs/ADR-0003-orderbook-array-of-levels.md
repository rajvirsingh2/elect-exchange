---
title: "ADR-0003: Array-of-levels order book with intrusive FIFO"
type: adr
tags: [adr, status/accepted, matching, perf/cache, perf/latency]
status: accepted
decision: "Per-side contiguous price-level array indexed by tick offset; intrusive FIFO per level over an order pool."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0003: Array-of-levels order book with intrusive FIFO

## Context
The book is the hottest data structure: every order touches it. We need
price-time priority with the lowest, most predictable latency. Access patterns:
find best opposite price, walk a level FIFO, post a remainder, cancel by id.

## Options considered
1. **`std::map<Price, Level>` (RB-tree)** — O(log n) per access, pointer-chasing
   across cache lines, node allocation per level. Simple but jittery. Rejected
   for the hot path.
2. **Binary heap of levels** — O(log n) best access, but no efficient cancel /
   arbitrary-level access, and poor locality. Rejected.
3. **Contiguous array of levels indexed by `price_ticks - floor` (chosen)** —
   O(1) level access, dense and cache-friendly, branch-free indexing. Bounded to
   a configured price band per symbol (consistent with ADR-0001). Best bid/ask
   cached as indices; advanced on depletion.

## Decision
`OrderBook<NumLevels, MaxOrders>`: two `std::array<Level, NumLevels>` (bids,
asks). Each `Level` is an intrusive doubly-linked FIFO (head/tail slot indices)
giving time priority. Orders live in a pre-allocated pool (`std::array<Node,
MaxOrders>`) with a free-list — zero allocation on the hot path. `O(1)` cancel
via an `id -> slot` map. Trades are delivered through a `TradeSink` callback so
the matcher can push straight into an `SpscRing` ([[ADR-0002-spsc-ring-design]]).
Convention: execution price = resting maker's price (price improvement to taker).

## Consequences
- Positive: O(1) common operations, contiguous/cache-friendly, no hot-path
  alloc, predictable latency.
- Negative / accepted costs:
  - **Bounded price band** — orders outside `[floor, floor+NumLevels)` are
    rejected (`RejectedPriceBand`). Band sizing is a per-symbol config decision.
  - **Best-index advance is a linear scan** today. For sparse books this is the
    first optimization target → bitset/`__builtin_ctzll` or a hierarchical
    summary to find the next occupied level in O(1)/O(log).
  - **`id -> slot` is a `std::unordered_map`** — convenient but the main
    remaining latency wart (hashing + indirection on every add/cancel). Replace
    with a dense `OrderId -> slot` array once id allocation is owned internally.

## Benchmarks / evidence
`BM_RestThenCancel`, `BM_RestAskThenCross` in `benchmarks/matching_bench.cpp`.
Correctness: 12 `OrderBook` tests (price priority, time priority, partial maker
fills, cancel + best recompute, sell symmetry, reject paths). → [[Latency-Log]].
