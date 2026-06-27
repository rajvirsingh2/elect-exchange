---
title: "MPMC Ring (ingress aggregator)"
type: component
component: core
tags: [component, core, concurrency, perf/lockfree, status/active, phase/11]
status: active
owner: Rajvir
updated: 2026-06-21
depends_on: ["[[SPSC-Ring]]"]
---

# MPMC Ring (ingress aggregator)

`exchange::core::MpmcRing<T, Capacity>` — bounded lock-free multi-producer /
multi-consumer queue (Vyukov). The fan-in primitive: many gateway threads →
one matching thread (and the inverse for fan-out), where [[SPSC-Ring]] (1:1)
doesn't apply.

## Public interface
```cpp
template <class T, std::size_t Capacity>   // power of two; T trivially copyable
class MpmcRing {
  bool push(const T&) noexcept;   // any producer thread; false if full
  bool pop(T& out) noexcept;      // any consumer thread; false if empty
  std::size_t size() const noexcept;
};
```

## Design (see [[ADR-0012-mpmc-ingress-aggregator]])
- Each cell carries a `seq` atomic; `push`/`pop` CAS a shared position and use
  the cell sequence to claim a slot, publishing via release/acquire.
- `enqueuePos_` / `dequeuePos_` on separate cache lines (producers and consumers
  don't share a line).
- Lock-free, allocation-free, bounded. Not wait-free (CAS retries under load).

## Test status (TDD — 3 tests green)
- [x] Single-thread FIFO, full at capacity, empty pop.
- [x] 4 producers × 50k → 1 consumer: every value exactly once.
- [x] 4 producers × 4 consumers: count conservation + exactly-once.

## Vs. SPSC
Use [[SPSC-Ring]] for every 1:1 stage edge (wait-free, cheaper). Use MPMC only
at genuine fan-in (ingress aggregator). Don't pay CAS where SPSC suffices.

## Next steps
- `MatchingWorker` variant with an `MpmcRing` inbound for multi-gateway feed.
- Shard producers across rings if CAS contention shows up under profiling.

## Links
- ADR: [[ADR-0012-mpmc-ingress-aggregator]]
- Sibling: [[SPSC-Ring]]
- Diagram: [[System-Overview]]
