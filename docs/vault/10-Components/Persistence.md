---
title: "Persistence / Event Log"
type: component
component: persistence
tags: [component, persistence, status/active, phase/3, perf/throughput]
status: active
owner: Rajvir
latency_budget_ns: 50
updated: 2026-06-21
depends_on: ["[[SPSC-Ring]]", "[[Matching-Engine]]"]
---

# Persistence / Event Log

## Responsibility
Durably record every state-changing event (`NEW_ORDER`, `TRADE_EXECUTED`,
`ORDER_CANCELLED`, …) to an append-only binary log, and reconstruct state by
replaying it. Runs on a consumer thread fed by the matcher's [[SPSC-Ring]] —
never on the matching hot path.

## Public interface (implemented)
```cpp
class EventLog {
  template<class Payload>
  std::uint64_t append(EventType, version, ts_ns, const Payload&);  // returns seq
  void          replay(Visitor&&) const;          // visitor(header, payloadSpan)
  bool          writeToFile(path) const;           // sequential I/O
  static EventLog loadFromFile(path);              // rebuilds seq/count
  static Payload  decode(payloadSpan);             // alignment-safe
};
```

## Layout (see [[ADR-0004-event-sourcing-log]])
- 24-byte `EventHeader{type, version, len, seq, ts_ns}` + fixed POD payload.
- `seq` monotonic/gap-free; `len` self-frames the stream.
- Append-only; replay stops cleanly at a truncated tail (recovery point).
- 8-aligned base + 8-sized records → production mmap + reinterpret is zero-copy.

## Invariants (under test)
- [x] `seq` monotonic and gap-free; `nextSeq`/`count` survive file reload.
- [x] File round-trip is byte-identical.
- [x] Replay yields records in append order; `decode<T>` round-trips payloads.
- [x] Fold over events reconstructs state (per-client position).
- [x] Truncated/corrupt tail → replay stops at last intact record.
- [x] Matcher emits `TRADE_EXECUTED` into the log; cold replay recovers it.

## Schemas
[[Events]] catalog · payloads: `NewOrderPayload` (40B), `TradePayload` (32B),
`CancelPayload` (16B).

## Next steps
- Snapshots/checkpoints so cold start folds only the tail.
- Canonical little-endian encode for cross-arch shipping.
- Postgres sink (batch/async) for post-trade analytics.

## Links
- ADR: [[ADR-0004-event-sourcing-log]]
- Upstream: [[Matching-Engine]] via [[SPSC-Ring]]
- Diagram: [[System-Overview]], [[Order-Lifecycle-Sequence]]
