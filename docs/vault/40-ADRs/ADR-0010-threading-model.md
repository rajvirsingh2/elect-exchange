---
title: "ADR-0010: Thread-per-stage with SPSC handoff and core pinning"
type: adr
tags: [adr, status/accepted, runtime, concurrency, perf/lockfree, perf/latency]
status: accepted
decision: "Each stage owns a thread; stages hand off via SpscRings; the matching thread is pinned to an isolated core."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0010: Thread-per-stage with SPSC handoff and core pinning

## Context
The engine and gateway worked inline on one thread (ADR-0009) — correct, but
the gateway's syscalls share a core with matching. Production needs the matching
thread isolated and never blocked by I/O, while staying lock-free.

## Options considered
1. **One thread, inline (status quo)** — simplest, but I/O jitter leaks into
   matching latency. Fine for tests, not production.
2. **Shared queues + mutex** — lock contention and unbounded jitter on the hot
   path. Rejected (the whole point of [[ADR-0002-spsc-ring-design]]).
3. **Thread-per-stage + SPSC rings (chosen)** — each edge is 1-producer/
   1-consumer, so the wait-free [[SPSC-Ring]] applies directly; the matching
   thread pins to an isolated core and only ever touches its own rings.

## Decision
`exchange::runtime::MatchingWorker<EngineT, RingCap>` owns the `Engine` and is
the **sole consumer** of an inbound `SpscRing<Inbound{conn,req}>` and the **sole
producer** of a reply `SpscRing<Outbound{conn,resp}>`. The gateway thread is the
other endpoint of both rings. Messages carry a connection id so replies route
back to the right socket. `runUntilStopped(stop, pinCore)` pins via
`pinCurrentThread` (best-effort) and spins with `cpuRelax()` (`pause`) when idle.

## Consequences
- Positive: matching runs alone on a pinned core, lock-free and allocation-free;
  I/O jitter is isolated to the gateway core; the design is the same SPSC
  primitive proven in Phase 1, now under real cross-thread load.
- Negative / accepted:
  - Busy-spin burns a core (intended for a dedicated HFT box; add an idle
    backoff for shared hardware).
  - `pinCurrentThread` may fail in constrained containers — best-effort by
    design, callers proceed unpinned.
  - Full gateway-thread ⇄ worker-thread socket assembly (3 threads incl. client)
    is the remaining wiring; the ring contract is proven here independently.
  - Multiple symbols → multiple workers + an MPMC ingress aggregator (next).

## Benchmarks / evidence
3 tests incl. a cross-thread run: a worker thread drains 20k orders from the
inbound ring while main feeds + collects replies; every fill and the engine's
volume/positions agree. `BM_WorkerSubmitThroughRing`: ~1.0 M orders/s through
the full ring→engine→ring path in a **Debug** build (Release+native+LTO far
higher). Total suite: 83 tests green. → [[Latency-Log]].
