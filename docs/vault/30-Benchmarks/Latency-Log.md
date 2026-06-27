---
title: "Latency Log"
type: benchmark
tags: [benchmark, perf/latency, moc]
status: living
component: all
updated: 2026-06-21
---

# Latency Log

Running history of micro-benchmark campaigns. One row per run; deep-dive notes
live as separate `#benchmark` notes (use the benchmark template) and are linked
in the last column. Dataview rollup of those notes:

```dataview
TABLE component, p50_ns AS "p50", p99_ns AS "p99", commit, preset
FROM #benchmark
WHERE type = "benchmark" AND file.name != this.file.name
SORT updated DESC
```

## Quick ledger

| Date | Component | What | p50 (ns) | p99 (ns) | Commit | Notes |
|---|---|---|---:|---:|---|---|
| 2026-06-21 | core | scaffold smoke bench (`BM_PriceCompare`) | — | — | (phase 0) | wiring only |
| 2026-06-21 | matching | OrderBook rest+cancel / rest+cross | — | — | (phase 2) | 26 tests green; bench in matching_bench.cpp |
| 2026-06-21 | persistence | EventLog append/replay | — | — | (phase 3) | 35 tests green; append-only + replay |
| 2026-06-21 | risk | RiskEngine check + STP | — | — | (phase 4) | 50 tests green; O(1) gate + STP |
| 2026-06-21 | marketdata | MarketData L1/L2/VWAP | — | — | (phase 5) | 59 tests green; delta-driven view |
| 2026-06-21 | engine | Engine submit/cancel end-to-end | — | — | (phase 6) | 66 tests green; runnable demo |
| 2026-06-21 | gateway | epoll round-trip / framing | — | — | (phase 7) | 76 tests green; loopback integration |
| 2026-06-21 | server | gateway->engine end-to-end | — | — | (phase 8) | 80 tests green; TCP order -> fill |
| 2026-06-21 | runtime | MatchingWorker SPSC throughput | 992 (debug) | — | (phase 9) | 83 tests green; ~1.0M ord/s debug, cross-thread |
| 2026-06-21 | runtime | ThreadedExchange 3-thread TCP | — | — | (phase 10) | 84 tests green; client->gateway->ring->matcher->fill |
| 2026-06-21 | core | MpmcRing fan-in (Vyukov) | — | — | (phase 11) | 87 tests green; 4P/4C exactly-once |
| 2026-06-21 | runtime | MPMC ingress (4 gateways->1 matcher) | — | — | (phase 12) | 88 tests green; fan-in deterministic |
| 2026-06-21 | matching | bitmask best-advance (ADR-0014) | 1271 (debug) | — | (phase 13) | 90 tests green; O(N)->O(N/64) advance |
| 2026-06-21 | matching | flat id->slot index (ADR-0015) | 328 (debug) | — | (phase 14) | 96 tests green; rest+cancel 576->328ns |
| 2026-06-21 | runtime | symbol sharding (N books/N cores) | — | — | (phase 15) | 99 tests green; 4 symbols parallel isolated |
| 2026-06-21 | all | RELEASE -O3 native (i9-12900K) | — | — | (phase 16) | SPSC 1.26ns, book rest+cancel 27ns, submit 279ns/3.59M ops |

## Budget allocation (end-to-end target)
Provisional split of a sub-µs wire-to-wire budget; refine as stages land.

| Stage | Budget (ns) |
|---|---:|
| Gateway parse / deserialize | 150 |
| Risk & validation (O(1)) | 100 |
| Matching engine | 300 |
| Market-data publish (handoff) | 100 |
| Event-log append (handoff) | 50 |
| **Total (hot path)** | **~700** |
