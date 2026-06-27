---
title: "ADR-0017: First optimized measurement pass"
type: adr
tags: [adr, status/accepted, perf/latency, perf/throughput]
status: accepted
decision: "Validate the sub-µs goal with -O3 -march=native micro-benchmarks; compute pipeline measures ~279 ns end-to-end."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0017: First optimized measurement pass

## Context
Every prior phase quoted Debug benchmark numbers (correctness-build). The
sub-microsecond design goal had never been measured at optimization. Phase 16
builds the hot-path benchmarks at `-O3 -march=native` on real hardware and
records the numbers.

## Method
GCC `-O3 -march=native -DNDEBUG -std=c++2b`, Google Benchmark, Intel i9-12900K.
Measured loops compiled optimized (harness lib Debug — constant overhead). Book
sizes trimmed for sandbox compile limits; single-threaded, uncontended.

## Findings
- `Price`/`Quantity` ops: 0.22 ns (one cycle) — the fixed-point choice (ADR-0001)
  costs nothing.
- `SpscRing` round-trip: **1.26 ns** — the inter-stage handoff is effectively
  free; the wait-free design (ADR-0002) pays off.
- `MpmcRing`: 11.4 ns uncontended — ~9x the SPSC cost, confirming "MPMC only at
  fan-in" (ADR-0012).
- OrderBook rest+cancel **27 ns**, rest+match+trade **36 ns** — the Phase-13/14
  optimizations (bitmask best-advance, flat id→slot) land it ~10x under its
  300 ns matching budget.
- **Engine end-to-end submit: 279 ns (3.59 M ord/s)** — risk → match → event log
  → market data → reply, under the full 700 ns wire-to-wire budget before the
  network leg.

## Decision / consequences
The sub-µs goal is **met** for the in-process compute path with large headroom;
the dominant remaining costs are the network and gateway parse (the Phase-0
unknowns), not matching. Recorded in [[Performance-Report]] and [[Latency-Log]].
Next: pinned `isolcpus` box + `perf` for true cross-core latency and p99/p99.9
tails; pre-sized event log to remove its amortized-resize tail; optional LTO.

## Evidence
[[Performance-Report]] (full table + Debug→Release deltas). 99 functional tests
remain green; this phase added no behavior, only measurement.
