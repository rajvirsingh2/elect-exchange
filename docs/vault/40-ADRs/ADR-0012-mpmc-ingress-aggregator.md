---
title: "ADR-0012: Bounded MPMC ring for multi-gateway ingress"
type: adr
tags: [adr, status/accepted, runtime, concurrency, perf/lockfree]
status: accepted
decision: "Fan-in (N gateways -> 1 matcher) uses a bounded Vyukov MPMC queue; 1:1 edges stay SPSC."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0012: Bounded MPMC ring for multi-gateway ingress

## Context
[[ADR-0002-spsc-ring-design]] chose SPSC for 1:1 stage edges and explicitly
deferred the genuine fan-in point: multiple gateway threads (or symbols)
enqueueing onto one matching thread's intake. That edge is multi-producer and
needs its own primitive.

## Options considered
1. **Mutex-guarded queue** — simple, but lock contention across producer cores
   reintroduces the jitter SPSC was chosen to avoid. Rejected.
2. **Per-producer SPSC ring + matcher round-robin drains** — keeps everything
   SPSC, but the matcher pays O(producers) polling and ordering is awkward.
   Viable fallback; more moving parts.
3. **Bounded Vyukov MPMC queue (chosen)** — one ring, many producers, many
   consumers, lock-free via a per-cell sequence number + a CAS on a shared
   position. Bounded and allocation-free; the standard HFT fan-in primitive.

## Decision
`exchange::core::MpmcRing<T, Capacity>` (power-of-two): each cell holds a
`seq` atomic; `push`/`pop` CAS the enqueue/dequeue position and use the cell
sequence to claim a slot and publish via release/acquire. Positions are on
separate cache lines. Lock-free (not wait-free: CAS retries under contention).
1:1 edges keep the wait-free [[SPSC-Ring]]; only the ingress fan-in uses MPMC.

## Consequences
- Positive: real multi-producer fan-in with no locks; the matcher reads from one
  ring; bounded memory; same release/acquire publication discipline.
- Negative / accepted: CAS contention grows with producer count (mitigated by
  sharding producers across rings if needed); FIFO is global-ish, not strict
  per-producer (acceptable — sequencing is the matcher's job).
- Wiring: a `MatchingWorker` variant whose inbound ring is `MpmcRing` lets many
  gateway threads feed one matcher (next integration step).

## Benchmarks / evidence
3 tests: single-thread FIFO/full/empty; **4 producers × 50k → 1 consumer** with
every value seen exactly once (no loss/dup/corruption); **4 producers × 4
consumers** count-conservation with exactly-once delivery. `BM_MpmcRoundTrip`
measures the uncontended floor. Total suite: 87 tests green. → [[Latency-Log]].
