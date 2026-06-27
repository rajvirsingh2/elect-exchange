---
title: "ADR-0006: Market data as a delta-driven view on its own thread"
type: adr
tags: [adr, status/accepted, marketdata, perf/lockfree]
status: accepted
decision: "MD rebuilds an L1/L2/VWAP view from book deltas + trade ticks on a consumer thread, off the matching hot path."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0006: Market data as a delta-driven view on its own thread

## Context
Market data (L1, L2 depth, VWAP) must be published without slowing matching.
The matcher already emits trades and could emit per-level deltas. MD should not
read the book's internal structures (that would couple threads and pollute the
matcher's cache).

## Options considered
1. **MD reads the live book directly** — tight coupling, cross-thread access to
   the matcher's hot structures, lock or cache contention. Rejected.
2. **MD snapshots the whole book periodically** — simple but bursty and stale
   between snapshots. Rejected for L1/L2.
3. **MD rebuilds a view from a delta stream (chosen)** — the matcher pushes
   `BookDelta{side, price, newTotalQty}` and `TradeTick{price, qty}` into an
   SpscRing; MD consumes on its own thread and maintains an independent view.

## Decision
`exchange::marketdata::MarketData` keeps two price-ordered maps (bid/ask) keyed
by tick, updated by `onBookDelta` (newQty 0 removes a level), and trade
aggregates updated by `onTrade`. It exposes L1 (best bid/ask + size), L2
(`snapshot(side, span)` best-first, bounded by the caller's buffer), session
VWAP (`__int128` price*qty accumulator -> no overflow), volume, and last trade.
Inputs are deliberately decoupled from the book's internals.

## Consequences
- Positive: MD is fully off the hot path, independently threaded, and testable
  in isolation; VWAP is overflow-safe; depth snapshots are top-N by construction.
- Negative / accepted: ordered `std::map` gives O(log n) updates and clean
  top-N iteration — fine off the hot path. If MD ever bottlenecks, switch to a
  bounded array + cached best-N (same shape as the book, ADR-0003).
- Follow-up wiring: the matcher must emit a `BookDelta` whenever a level's
  resting total changes (rest/cancel/fill) and a `TradeTick` per execution,
  both via an SpscRing. Rolling/windowed VWAP is a later addition.

## Benchmarks / evidence
9 `MarketData` tests: L1 from deltas, best tracks better levels, level
update/removal + best recompute, L2 best-first ordering + output cap, VWAP math,
and a large-notional overflow-safety check. → [[Latency-Log]].
