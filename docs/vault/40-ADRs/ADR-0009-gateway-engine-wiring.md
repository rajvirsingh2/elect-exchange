---
title: "ADR-0009: Gateway↔Engine wiring via a handler bridge"
type: adr
tags: [adr, status/accepted, server, gateway, engine]
status: accepted
decision: "A thin OrderEntryHandler bridges WireRequest<->Engine; same-thread reactor today, SpscRing seam tomorrow."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0009: Gateway↔Engine wiring via a handler bridge

## Context
The gateway (epoll) and engine (risk+book+log+MD) are each built and tested.
Something must connect a decoded `WireRequest` to `Engine::submit`/`cancel` and
turn the result into a `WireResponse` — without coupling the two libraries.

## Decision
`exchange::server::OrderEntryHandler<EngineT>` holds an `Engine&` and is a
callable `(const WireRequest&) -> WireResponse`. Plugged into
`EpollServer::pollOnce(timeout, handler)`, it:
- translates the frame (`toNewOrder`), calls `submit`/`cancel`,
- maps the outcome to a `WireStatus` (0 accepted; 1..7 mirror `risk::Decision`;
  20..22 book rejects; 30 cancel-failed),
- returns filled/resting quantities in the reply frame.

A new `libs/server` owns this bridge so neither `gateway` nor `engine` depends
on the other; the underlying CMake target is `exchange_server_lib` to avoid a
name clash with the `apps/exchange_server` executable.

## Threading boundary (today vs. production)
- **Today:** single-threaded reactor — the handler touches the `Engine` only
  from the poll loop thread, so there is no locking and the design is exact and
  simple. Tests read engine state only after the loop thread joins.
- **Production:** the gateway thread decodes and pushes orders onto an inbound
  `SpscRing`; the matching thread (pinned) consumes, runs the engine, and pushes
  exec reports onto a reply ring the gateway drains. The handler is the seam
  that splits into those two ring endpoints — no interface change for clients.

## Consequences
- Positive: clients place real orders over TCP that flow risk → match → log →
  MD, with fills returned over the wire (proven end to end). Clean dependency
  graph; status codes are explicit and stable.
- Negative / accepted: single-thread coupling for now (the ring split is the
  documented next step); `cancel` still needs caller-supplied coordinates
  (ADR-0007 resting-order table will remove that).

## Benchmarks / evidence
4 tests: handler over a real Engine (resting accept, crossing fill, risk-reject
status mapping) and a **full loopback integration** — `EpollServer` + handler +
real `Engine`, a client rests an ask then buys through it over TCP, receives the
fill, and engine MD volume + both positions reflect the trade. Total suite: 80
tests green. → [[Latency-Log]].
