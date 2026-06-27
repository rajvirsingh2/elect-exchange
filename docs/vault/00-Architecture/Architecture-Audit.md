---
title: "Architecture Audit"
type: diagram
tags: [diagram, report, status/active]
status: active
updated: 2026-06-21
---

# Architecture Audit (full-codebase scan)

Scan of all 12 libraries (~4.4k LOC) for layering, instance model, duplication,
and dead code. Result: architecture is sound; one real duplication and three
dead methods were removed; a few low-risk recommendations remain. **99 tests
green after cleanup.**

## 1. Layering — clean acyclic DAG (verified)
Dependencies flow strictly downward; no cycles. Each arrow is a real include +
a declared CMake link.

```mermaid
flowchart TD
    core --> persistence & matching & marketdata
    matching --> risk & gateway
    core --> risk & engine & gateway
    risk --> engine
    persistence --> engine
    marketdata --> engine
    engine --> server
    gateway --> server
    server --> runtime
    engine --> runtime
    classDef base fill:#1f2a3a,stroke:#6ca0e0,color:#fff;
    class core base;
```

- `core` depends on nothing (types, rings, flat index). Correct foundation.
- No upward or sideways leaks: e.g. `gateway` never depends on `engine`; the
  `server` bridge is the only thing that knows both (ADR-0009).
- Verdict: **proper hexagonal-ish layering**; the matcher core has zero
  knowledge of I/O.

## 2. Instance model ("singletons")
There are **no global singletons** — deliberately. Singletons would defeat the
per-shard, per-thread ownership the design relies on and make testing harder.
Instead, "single instance where it matters" is enforced by *ownership*:
- **One book per symbol, single-writer** (ADR-0003) — owned by one `Engine`,
  mutated by exactly one matching thread.
- **One `Engine`/`RiskEngine`/`MarketData` per shard** — owned by a
  `MatchingWorker`; never shared mutably across threads.
- **One matcher thread per shard** (`ShardedMatcher`, ADR-0016).
Cross-thread sharing is only ever through the lock-free rings. Verdict: correct
— ownership-based, not global-state-based.

## 3. Duplication — found & removed
- **`MatchingWorker` vs `MpmcMatchingWorker`** were ~95% identical (same
  `Inbound`/`Outbound`, `step()`, `runUntilStopped()`), differing only in ring
  type. **Fixed**: `MatchingWorker` is now parameterized on a ring
  template-template param (default `SpscRing`); `MpmcMatchingWorker` is a one-
  line alias (`= MatchingWorker<…, MpmcRing>`). ~130 duplicated lines removed;
  the old header is a forwarding shim. Both topologies share one implementation.

## 4. Dead code — removed
- `OrderBook::restingCount()` — never referenced.
- `RiskEngine::known()` — never referenced.
- `MatchingWorker::pinned()` / `MpmcMatchingWorker::pinned()` (+ the write-only
  `pinned_` member) — never read.
- Stale comment in `order_book.hpp` ("linear scan today") refreshed to point at
  the ADR-0014 bitmask.

## 5. Remaining recommendations (low risk, not yet done)
- **Test socket helpers** (`connectLoopback`/`readFull`/`writeAll`) are copied
  in 3 test files (gateway, server, runtime). Extract a small `test_support`
  header to dedup. Low harm (test-local), modest churn — deferred.
- **`server` CMake** declares `engine, gateway` but its headers also use
  `core/matching/risk` (obtained transitively). Add explicit links for clarity.
- **Per-shard risk** (ADR-0016): position/credit are per shard; a cross-symbol
  global credit limit needs a shared risk service. Tracked, not a defect.
- **Benchmark `NullSink`** is defined per bench file — trivial, leave as-is.

## Verdict
Architecture is coherent and well-layered with no global mutable state. After
removing the one real duplication and three dead methods, the tree is clean.

## Links
[[System-Overview]] · [[Performance-Report]] · ADR-0003/0010/0013/0016
