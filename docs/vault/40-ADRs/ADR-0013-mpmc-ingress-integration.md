---
title: "ADR-0013: MPMC ingress integration (many gateways, one matcher)"
type: adr
tags: [adr, status/accepted, runtime, concurrency, perf/lockfree]
status: accepted
decision: "MpmcMatchingWorker uses MpmcRing for inbound/reply so N gateway threads fan into one matcher; replies route by conn id."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0013: MPMC ingress integration (many gateways, one matcher)

## Context
[[ADR-0012-mpmc-ingress-aggregator]] delivered the `MpmcRing` primitive. The
threaded assembly so far (ADR-0011) used SPSC inbound — one gateway thread only.
Real deployments have several gateway threads (more connections, more cores)
feeding one matcher per symbol. That fan-in needs the MPMC ring wired in.

## Decision
`exchange::runtime::MpmcMatchingWorker<EngineT, RingCap>` mirrors
`MatchingWorker` but its inbound and reply rings are `MpmcRing`:
- **inbound** — N gateway producers → 1 matcher consumer (N:1).
- **replies** — 1 matcher producer → N gateway consumers (1:N); any gateway
  thread may pop a reply and `writeTo` its `conn` fd (fds are process-global).
The single matcher remains the only thread touching the engine, so the engine
stays lock-free and single-owner; only the ring edges are multi-threaded.

## Why keep one matcher (not multi-consumer matching)?
The order book is single-writer by design (ADR-0003) — correctness and cache
locality depend on it. Scale-out is **sharding by symbol** (one pinned matcher
per book), not multiple consumers on one book. MPMC is for the ingress edge, not
the match itself.

## Consequences
- Positive: many gateway threads now feed one matcher with no locks; same engine,
  same handler; a clean path to per-symbol sharding (one worker per symbol).
- Negative / accepted: MPMC CAS costs more than SPSC under heavy producer
  contention — use only where fan-in is real; 1:1 edges stay [[SPSC-Ring]].
  Global FIFO across gateways is approximate (fine; the matcher sequences).

## Benchmarks / evidence
`MpmcIngress.ManyGatewaysFanIntoOneMatcher`: 4 gateway threads push 4000 orders
(disjoint id ranges) into one MPMC-inbound matcher; because total buy qty equals
the resting ask qty, the final state is deterministic regardless of interleaving
— volume 4000, positions +4000/-4000, book empty, every reply delivered. Total
suite: 88 tests green. → [[Latency-Log]].
