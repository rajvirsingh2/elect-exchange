---
title: "ADR-0002: SPSC ring as the inter-stage handoff primitive"
type: adr
tags: [adr, status/accepted, concurrency, perf/lockfree]
status: accepted
decision: "Stages hand off via bounded wait-free SPSC rings, not locks or MPMC."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0002: SPSC ring as the inter-stage handoff primitive

## Context
The pipeline is a chain of single-threaded stages (gateway → risk → matching →
{marketdata, eventlog}). They must exchange messages without locks (contention
kills tail latency) and without allocation on the hot path. Each edge in the
chain has exactly one writer and one reader.

## Options considered
1. **Mutex + `std::queue`** — simple, but lock acquisition + the allocation per
   node blow the latency budget and add unbounded jitter. Rejected.
2. **MPMC lock-free queue** — general, but needs CAS loops (not wait-free) and
   more atomics/coherence traffic than the 1:1 case requires. Overkill where the
   topology is genuinely single-producer/single-consumer. Reserve for the true
   fan-in (multiple gateways → matching).
3. **SPSC ring (chosen)** — wait-free (no CAS retries), one release/acquire pair
   per op, cache-line-split indices, index caching to avoid remote loads.

## Decision
Use `exchange::core::SpscRing<T, Capacity>` for every 1:1 stage edge. Power-of-
two capacity, monotonic counters, `alignas(64)` head/tail, per-side cached
counterpart index. Payload must be trivially copyable. A genuine fan-in point
(N producers → 1 consumer) will get a separate MPMC primitive in a later ADR.

## Consequences
- Positive: wait-free, allocation-free, no false sharing, minimal coherence
  traffic; clean happens-before via release/acquire.
- Negative: rigid 1:1 topology (by design); full ring returns `false`, so each
  call site must choose a backpressure policy (busy-spin at edge, never stall
  the matcher).
- Follow-up: batch push/pop API; a sequenced MPMC ring for ingress aggregation.

## Benchmarks / evidence
`BM_SpscRoundTrip` (same-core ~19.8 ns Debug). Concurrency correctness proven by
the 1M-item ordered producer/consumer test under the `dev` (TSan) preset.
Cross-core latency to be logged in [[Latency-Log]].
