---
title: "ADR-0008: epoll gateway with fixed-size binary frames"
type: adr
tags: [adr, status/accepted, gateway, net, perf/latency]
status: accepted
decision: "Order entry over a non-blocking epoll reactor using fixed-size POD frames; framing logic is pure and unit-tested."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0008: epoll gateway with fixed-size binary frames

## Context
The exchange needs a network edge for order entry with low, predictable
latency. TCP is a byte stream, so message framing must tolerate partial reads
and coalesced frames. We also want the framing logic testable without sockets.

## Options considered
1. **Length-prefixed variable frames** — flexible, but needs a 2-step read and
   bounds checks. Overkill while every message is fixed-shape.
2. **Text/JSON protocol** — easy to debug, far too slow to parse on the hot path.
3. **Fixed-size POD frames (chosen)** — `WireRequest` (48B) / `WireResponse`
   (32B), trivially copyable. Framing reduces to "do I have sizeof(T) bytes?",
   decode is a `memcpy` (zero-copy-friendly via reinterpret on an aligned buf).

## Decision
- **Protocol** (`protocol.hpp`): fixed POD frames + `toNewOrder` translation.
- **`FrameAssembler<T>`** (`frame.hpp`): pure stream→frame reassembly. Buffers a
  partial tail, emits each complete frame. No sockets → fully unit-tested
  (split frames, byte-at-a-time, coalesced).
- **`EpollServer`** (`epoll_server.hpp`): non-blocking reactor — `socket` +
  `SOCK_NONBLOCK`, `SO_REUSEADDR`, `accept4`, `TCP_NODELAY`, level-triggered
  `EPOLLIN`. One `FrameAssembler` per connection; `pollOnce(timeout, handler)`
  runs one epoll batch and is the seam a test (or the main loop) drives.

## Consequences
- Positive: framing is trivial and provably correct in isolation; decode is a
  memcpy; the reactor is a thin, single-threaded loop (pins to a gateway core in
  production). Proven by loopback integration tests (round-trip + split-write).
- Negative / accepted / follow-ups:
  - Host-native endianness on the wire — add a canonical little-endian encode
    for heterogeneous clients.
  - `writeAll` is best-effort; real backpressure (queue + `EPOLLOUT`) is a TODO.
  - Level-triggered for simplicity; edge-triggered (`EPOLLET`) + drain loop is
    the latency optimization.
  - The handler currently runs inline; production forwards decoded orders to the
    matching shard via an [[SPSC-Ring]] and writes exec reports from the reply ring.

## Benchmarks / evidence
10 tests: protocol sizes/translation, `FrameAssembler` (single, multiple,
split, byte-at-a-time, trailing partial), and two real loopback integration
tests (`EpollServer` round-trip + frame split across two writes). → [[Latency-Log]].
