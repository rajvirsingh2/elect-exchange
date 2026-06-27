---
title: "ADR-0016: Symbol sharding for horizontal scale-out"
type: adr
tags: [adr, status/accepted, runtime, concurrency, perf/latency]
status: accepted
decision: "Scale across cores by sharding symbols to independent matching workers (symbol % NumShards), not by parallelizing one book."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0016: Symbol sharding for horizontal scale-out

## Context
One matching thread saturates one core. The order book is single-writer by
design (ADR-0003/0013) — you can't add consumers to a book without breaking
correctness and cache locality. Yet a real venue lists many instruments. How do
we use N cores?

## Decision
Shard by **symbol**: `ShardedMatcher<EngineT, RingCap, NumShards>` owns N
independent `MpmcMatchingWorker`s, each with its own engine/book on its own
pinned core. A symbol routes to exactly one shard (`symbol % NumShards`), so
each book keeps its single writer while N books run in parallel with **zero
shared mutable state**. The wire gained a `symbol` field (repurposed reserved
bytes — frame size unchanged); the gateway routes by it. Accounts register on
every shard (a client may trade any symbol).

## Consequences
- Positive: linear scale across cores by instrument; books never contend; each
  shard is the same proven single-symbol engine. Routing is a single modulo.
- Negative / accepted:
  - **Risk is per-shard** today — position/credit are tracked per book, so a
    cross-symbol global credit limit isn't enforced. Fine for per-symbol limits;
    a shared risk service (or an account-sharded risk ring) is the upgrade.
  - Hot symbols can imbalance shards (`symbol % N`). A load-aware symbol→shard
    map fixes it without changing the model.
  - Single price floor across shards here; per-symbol floors are a config knob.

## Why not parallelize one book?
The book's correctness (price-time priority) and speed (single-writer cache
lines, the Phase-13/14 optimizations) depend on exactly one mutator. Sharding
keeps that invariant and still uses every core.

## Benchmarks / evidence
3 tests: routing-map correctness; route-to-correct-shard isolation; and 4 shards
matching 4 symbols **in parallel on 4 threads** — each shard ends with exactly
its own symbol's volume (500), correct positions, empty book, and no
cross-shard leakage. Total suite: 99 tests green. → [[Latency-Log]].
