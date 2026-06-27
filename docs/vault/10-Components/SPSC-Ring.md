---
title: "SPSC Ring Buffer"
type: component
component: core
tags: [component, core, concurrency, perf/lockfree, perf/cache, status/active, phase/1]
status: active
owner: Rajvir
latency_budget_ns: 20
updated: 2026-06-21
depends_on: ["[[Matching-Engine]]"]
---

# SPSC Ring Buffer

`exchange::core::SpscRing<T, Capacity>` — the wait-free handoff primitive
between pipeline stages (gateway→risk, matching→marketdata, matching→eventlog).

## Responsibility
Move trivially-copyable messages from exactly one producer thread to exactly
one consumer thread, in FIFO order, with no locks, no allocation, and bounded
(wait-free) per-operation cost. Does NOT do fan-out (that's MPMC, a later
primitive) and does NOT block — a full ring returns `false` (caller decides
backpressure policy).

## Public interface
```cpp
template <typename T, std::size_t Capacity>  // Capacity = power of two
class SpscRing {
  bool push(const T&) noexcept;           // producer thread only
  template<class...A> bool emplace(A&&...);// producer thread only
  bool pop(T& out) noexcept;               // consumer thread only
  std::size_t size() const noexcept;       // approximate under contention
  static constexpr std::size_t capacity();
};
```

## Memory layout & why
- `Capacity` is a compile-time power of two → index = `counter & (Capacity-1)`,
  no division on the hot path.
- `tail_` (producer) and `head_` (consumer) are each `alignas(64)` on their own
  cache line → no **false sharing** ping-pong between the two cores.
- Each side keeps a plain (non-atomic) cache of the *other* side's index
  (`cachedHead_`, `cachedTail_`). The common case (ring neither full nor empty)
  never loads the remote atomic → minimal cache-coherence traffic.
- Monotonic 64-bit counters; `size = tail - head` via unsigned modular
  arithmetic → all `Capacity` slots usable (no sacrificed slot).
- `T` is `static_assert`'d trivially copyable → publish is a slot store, no
  per-element ctor/dtor.

## Concurrency model
| Operation | Owns | Reads remote with | Publishes with |
|---|---|---|---|
| `push` | `tail_` | `head_` acquire (only when cache says full) | `tail_` release |
| `pop`  | `head_` | `tail_` acquire (only when cache says empty) | `head_` release |

The release store + acquire load pair is the happens-before edge: the
consumer's acquire-load of `tail_` synchronizes-with the producer's
release-store, guaranteeing the slot write is visible before the index bump.

## Invariants
- [x] FIFO preserved across index wrap.
- [x] No item lost/duplicated under concurrent push/pop.
- [x] `push` on full / `pop` on empty return false without mutating payload.
- [x] All `Capacity` slots usable.

## Test plan (written first → all green)
- [x] empty/full boundaries, fill-to-capacity, slot reuse after pop
- [x] FIFO across wrap (1000 interleaved ops on Capacity=4)
- [x] emplace forwards ctor args
- [x] **concurrent** 1M-item producer/consumer strict-sequence check (run
      under the `dev` preset's TSan/ASan to validate ordering)

## Latency budget
Target ≤ 20 ns round-trip. Debug measurement: ~19.8 ns same-core round-trip
(`BM_SpscRoundTrip`); Release+native expected low single-digit ns. Cross-core
number (the real one) to be measured with two pinned threads. → [[Latency-Log]].

## Open questions
- Batch `push_n`/`pop_n` API to amortize the release fence across a burst?
- Huge-page backing for very large rings?

## Links
- ADR: [[ADR-0002-spsc-ring-design]]
- Consumers: [[Matching-Engine]], [[Market-Data-Publisher]], [[Persistence]]
- Diagram: [[System-Overview]]
