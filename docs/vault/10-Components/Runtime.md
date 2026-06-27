---
title: "Runtime (threading layer)"
type: component
component: runtime
tags: [component, runtime, concurrency, perf/lockfree, status/active, phase/9]
status: active
owner: Rajvir
latency_budget_ns: 0
updated: 2026-06-21
depends_on: ["[[SPSC-Ring]]", "[[Engine]]", "[[Server]]", "[[Gateway]]"]
---

# Runtime (threading layer)

## Responsibility
Run the engine on a dedicated, pinned matching thread fed by lock-free
[[SPSC-Ring]]s — the production realization of the seam ADR-0009 described.

## Pieces (implemented)
```cpp
bool pinCurrentThread(int core);   // affinity (best-effort); cpuRelax() = pause
struct Inbound  { std::uint64_t conn; WireRequest  req;  };   // ring payloads
struct Outbound { std::uint64_t conn; WireResponse resp; };

template <class EngineT, std::size_t RingCap>
class MatchingWorker {
  EngineT& engine();
  SpscRing<Inbound,RingCap>&  inbound();   // gateway -> matcher
  SpscRing<Outbound,RingCap>& replies();   // matcher -> gateway
  bool step();                             // pop -> handle -> push (one msg)
  void runUntilStopped(std::atomic<bool>& stop, int pinCore = -1);
};
```

## Design (see [[ADR-0010-threading-model]])
- Worker is the sole consumer of `inbound` and sole producer of `replies` →
  SPSC on each edge → the wait-free [[SPSC-Ring]] applies directly.
- Matching thread pins to an isolated core; `cpuRelax()` (`pause`) when idle.
- Connection id on each message routes the reply back to the right socket.

## Test status (TDD — 3 tests green)
- [x] Affinity is best-effort (no crash on a constrained host).
- [x] `step()` processes one order through the rings.
- [x] **Cross-thread**: worker drains 20k orders while main feeds + collects;
      every fill + engine volume/positions agree.

## Performance
`BM_WorkerSubmitThroughRing`: ~1.0 M orders/s through ring→engine→ring in a
Debug build. Release+native+LTO with a pinned isolated core is the real number.
See [[Latency-Log]].

## Next steps
- Assemble gateway thread ⇄ worker thread over sockets (3-thread end-to-end).
- MPMC ingress aggregator for multi-symbol / multi-gateway fan-in.
- Idle backoff option for shared hardware; per-shard workers.

## Links
- ADR: [[ADR-0010-threading-model]]
- Diagram: [[System-Overview]], [[Order-Lifecycle-Sequence]]
