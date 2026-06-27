---
title: "ADR-0004: Event-sourcing via an append-only fixed-layout log"
type: adr
tags: [adr, status/accepted, persistence, perf/throughput]
status: accepted
decision: "Source of truth is an append-only binary log of fixed-layout records; state is a fold over it."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0004: Event-sourcing via an append-only fixed-layout log

## Context
We need durability and exact post-trade reconstruction without putting I/O on
the matching hot path. The matcher already emits trades/acks through a
[[SPSC-Ring]]; a consumer thread must persist them and feed analytics.

## Options considered
1. **Mutable row store (write current state)** — loses history, hard to audit,
   random I/O. Rejected.
2. **Append-only event log, state = fold over events (chosen)** — sequential
   writes (fast, SSD/HDD friendly), full audit trail, deterministic replay,
   trivially shippable to PostgreSQL for analytics.
3. **WAL + checkpoint** — a later optimization layered on (2), not a different
   model. Deferred.

## Decision
`exchange::persistence::EventLog`: a contiguous byte buffer of records, each a
fixed 24-byte `EventHeader` (`type, version, len, seq, ts_ns`) + a trivially-
copyable payload (`NewOrderPayload`, `TradePayload`, `CancelPayload`, …).
- `seq` is monotonic and gap-free; `len` makes the stream self-framing.
- `append()` is the only mutation — no random writes (append-only invariant).
- `writeToFile`/`loadFromFile` are sequential; `replay(visitor)` walks records
  in order and stops cleanly at a truncated/corrupt tail (crash-recovery point).
- Layout is stable + additive-versioned: never reorder/resize existing fields;
  append fields and bump `version`.

## Consequences
- Positive: sequential I/O, full replay/audit, deterministic state rebuild,
  clean handoff to Postgres. Buffer base is 8-aligned and records are 8-sized,
  so a production reader can `mmap` + reinterpret records **zero-copy** (the
  in-test `decode()` uses `memcpy`, which is alignment-safe and still cheap).
- Negative / accepted costs:
  - Replay cost grows with history → add periodic **snapshots/checkpoints** so
    cold start folds only the tail (future ADR).
  - Endianness is host-native today; cross-arch shipping needs a canonical LE
    encode (noted, not yet required).

## Benchmarks / evidence
9 `EventLog` tests: monotonic seq, record layout, byte-identical file
round-trip, ordered replay, fold-to-state, truncated-tail recovery, and the
`OrderBook -> EventLog` integration (matcher TradeSink appends, cold replay
recovers the trade). → [[Latency-Log]].
