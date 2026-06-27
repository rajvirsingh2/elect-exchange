---
title: "ADR-0015: Flat open-addressing index for id -> slot"
type: adr
tags: [adr, status/accepted, matching, perf/latency, perf/cache]
status: accepted
decision: "Replace std::unordered_map id->slot with a fixed-capacity open-addressing index (linear probe, backward-shift delete)."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0015: Flat open-addressing index for id -> slot

## Context
ADR-0003 named the last hot-path wart: `OrderBook::locate_` was a
`std::unordered_map<OrderId, slot>`. Every add and cancel hashed a key, chased a
pointer to a heap-allocated node, and (on insert) could allocate. That's a cache
miss and an allocation on the matching critical path.

## Options considered
1. **Dense `OrderId -> slot` array** — O(1), zero hashing, but requires the
   exchange to own/bound order ids. Our ids arrive arbitrary from the wire.
   Deferred until id allocation is internalized.
2. **`std::unordered_map` (status quo)** — correct but node-based: hashing +
   indirection + allocation. Rejected for the hot path.
3. **Fixed-capacity open-addressing index (chosen)** — one contiguous bucket
   array, linear probing, `splitmix64` hash, **backward-shift deletion** (no
   tombstones). No allocation ever; cache-friendly probing; arbitrary keys.

## Decision
`exchange::core::FlatHashIndex<Capacity>` (power-of-two): `find/insert/erase`,
`splitmix64` finalizer for spread, backward-shift deletion to keep probe chains
tight under heavy cancel/fill churn. The book sizes it at
`nextPow2AtLeast(MaxOrders * 2)` so the load factor stays <= 0.5 (short probes).
`OrderBook::locate_` now uses it; `<unordered_map>` is gone from the matcher.

## Consequences
- Positive: no hot-path allocation, no pointer chasing; measured ~43% faster
  rest+cancel. Deterministic memory (one array sized at compile time).
- Negative / accepted: capacity is fixed (must exceed peak live orders — the
  book guarantees it via MaxOrders); backward-shift deletion is subtle (covered
  by a model-based stress test); GCC/Clang-friendly, portable C++.

## Benchmarks / evidence
6 `FlatHashIndex` tests incl. a **200k-op model-based stress vs an
unordered_map oracle** (the test that exercises backward-shift deletion); the
book's 19 matching tests stay green. `BM_RestThenCancel`: **576 ns -> 328 ns**
(Debug); `BM_RestAskThenCross`: 596 ns -> 353 ns. Total suite: 96 tests green.
→ [[Latency-Log]].
