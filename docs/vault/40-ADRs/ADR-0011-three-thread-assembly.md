---
title: "ADR-0011: Three-thread assembly (gateway ⇄ matcher over SPSC)"
type: adr
tags: [adr, status/accepted, runtime, gateway, net, concurrency, perf/latency]
status: accepted
decision: "Gateway thread decodes to an inbound ring; pinned matcher thread replies to an outbound ring; conn=fd routes replies."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0011: Three-thread assembly (gateway ⇄ matcher over SPSC)

## Context
Phases 7–9 produced an epoll gateway, the engine, the wire↔engine handler, and a
ring-fed matching worker — each proven in isolation. They must now run as the
intended production shape: I/O on a gateway thread, matching alone on a pinned
core, connected only by lock-free rings.

## Decision
`exchange::runtime::ThreadedExchange<EngineT, RingCap>` composes a
`MatchingWorker` and an `EpollServer`:
- **Gateway thread** (`runGateway`): `EpollServer::pollOnceFramed` decodes each
  frame and pushes `Inbound{conn=fd, req}` onto the inbound ring; then drains the
  reply ring and `writeTo(conn)` sends each `WireResponse` back to its socket.
- **Matching thread** (`runMatching`): `MatchingWorker::runUntilStopped` drains
  the inbound ring, runs the engine, pushes `Outbound{conn, resp}` to the reply
  ring; pinned to an isolated core.

To support async replies without breaking the inline path, `EpollServer` gained
`pollOnceFramed(onFrame(fd,req))` and `writeTo(fd,resp)` (additive; the original
`pollOnce(handler)` still works — gateway's 10 tests stay green).

## Why this shape
- Each ring edge is strictly SPSC (gateway produces inbound / consumes replies;
  matcher consumes inbound / produces replies) → the wait-free [[SPSC-Ring]]
  applies, no locks anywhere on the order path.
- Connection id = fd is the routing key, so replies return to the right client.
- The matcher never makes a syscall and never shares its core with I/O.

## Consequences
- Positive: a networked client now drives the pinned, lock-free matcher
  end-to-end. The architecture is in production form.
- Negative / accepted: `conn=fd` reuse after close is a known hazard (validate
  liveness / use a generation counter); single gateway + single matcher today —
  multi-gateway / multi-symbol needs the MPMC ingress aggregator (next); reply
  backpressure (`EPOLLOUT`) still a TODO.

## Benchmarks / evidence
`ThreadedExchange.ClientOverTcpDrivesPinnedMatcher`: a real TCP client sends a
resting ask + 1000 buys; the gateway thread rings them to the matcher thread and
streams 1001 fills back over the wire; engine volume + both positions agree.
Total suite: 84 tests green. → [[Latency-Log]].
