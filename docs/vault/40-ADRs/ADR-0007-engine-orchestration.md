---
title: "ADR-0007: Single-shard Engine orchestrator as the threading seam"
type: adr
tags: [adr, status/accepted, engine, concurrency]
status: accepted
decision: "One Engine owns risk+book+log+MD for a symbol shard; downstream sinks are seams that become SpscRings."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0007: Single-shard Engine orchestrator as the threading seam

## Context
The components (risk, book, event log, market data) are each tested in
isolation. Something must compose them into the per-order flow and define where
the thread boundaries fall.

## Decision
`exchange::engine::Engine<NumLevels, MaxOrders>` owns a `RiskEngine`,
`OrderBook`, `EventLog`, and `MarketData` for one symbol shard, and runs
single-threaded (in production: pinned to one isolated core). `submit(order)`:
1. risk gate — reject short-circuits before the book (logs `ORDER_REJECTED`);
2. log `NEW_ORDER`;
3. match — a `TradeSink` lambda fans each fill out to the log (`TRADE_EXECUTED`),
   market data (trade tick), and risk (position for both maker and taker);
4. publish touched opposite-side levels to MD as `BookDelta`s (final qty);
5. rest remainder — log `ORDER_ACCEPTED`, `risk.onResting`, MD `BookDelta`.

The downstream sinks (event log, market data) are owned **inline** today so the
whole path is unit-testable. They are the explicit seam: in production each
becomes an `SpscRing` to a consumer thread (persistence writer, MD publisher),
with the matcher pinned and never blocking on them.

## Consequences
- Positive: one place to read the lifecycle; end-to-end tests possible without
  threads; the seam to real threading is a drop-in (sink -> ring push).
- Negative / accepted:
  - `cancel()` needs the order's coordinates from the caller (no internal
    resting-order table yet) — the gateway/session tracks them for now.
  - `submit()` logs `NEW_ORDER` before the book's price-band check; a band
    reject leaves a `NEW_ORDER` with no follow-up. **Insight:** price-band
    validation belongs in the risk/validation stage (move it there so the
    book's reject becomes unreachable in normal flow). Tracked as follow-up.
  - Maker open-order/exposure bookkeeping on fill is approximate (position is
    exact). Refine when the resting-order table lands.

## Benchmarks / evidence
7 end-to-end `Engine` tests (risk reject short-circuit, resting fan-out,
crossing fan-out to log+MD+risk, partial cross, cancel, cold replay, position
limit). Runnable demo: `apps/exchange_server` drives the pipeline in-process.
Two test-expectation bugs found during verification clarified real semantics
(resting also logs an ACK; position limits key off realized fills). → [[Latency-Log]].
