---
title: "ADR-0001: Fixed-point integral price representation"
type: adr
tags: [adr, status/accepted, matching, perf/latency]
status: accepted
decision: "Represent price as int64 ticks (scale 1e4), never floating point."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0001: Fixed-point integral price representation

## Context
Price is the comparison key for price-time priority and a candidate array
index for the order book. It must be exact, deterministic across compilers,
trivially copyable into the event log, and cheap to compare.

## Options considered
1. **`double`** — natural arithmetic, but non-associative rounding, compiler/
   `-ffast-math` sensitivity, and `==` on prices is unsafe. Rejected.
2. **`int64` ticks (chosen)** — exact, branch-free `<=>`, usable as a dense
   index after subtracting a band floor. Needs an agreed scale.
3. **Decimal / 128-bit** — exact but wider, slower, and overkill for a single
   venue tick grid.

## Decision
`Price` wraps `int64` ticks with `kScale = 10'000`. Floating point is allowed
only off the hot path (`fromDouble` at ingest/config). See
`libs/core/include/exchange/core/types.hpp`.

## Consequences
- Positive: deterministic, 8 bytes, defaulted `operator<=>`, exact level keys.
- Negative: scale is a compile-time choice; multi-venue tick grids need a
  per-symbol scale (revisit in a future ADR).
- Follow-up: order-book level addressing will subtract a per-symbol price band
  floor to index a contiguous array of levels.

## Benchmarks / evidence
`BM_PriceCompare` in `benchmarks/core_bench.cpp`; results -> [[Latency-Log]].
