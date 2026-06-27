---
title: "Gateway (epoll TCP)"
type: component
component: gateway
tags: [component, gateway, net, status/active, phase/7, perf/latency]
status: active
owner: Rajvir
latency_budget_ns: 150
updated: 2026-06-21
depends_on: ["[[Matching-Engine]]", "[[SPSC-Ring]]"]
---

# Gateway (epoll TCP)

## Responsibility
Terminate client TCP connections, decode order-entry frames, and forward
validated orders inbound (to risk/matching) while writing execution reports
back. Non-blocking epoll reactor; in production pinned to a gateway core and
connected to the matching shard via an [[SPSC-Ring]].

## Pieces (implemented)
```cpp
struct WireRequest  { ... };  // 48B fixed POD frame (order entry)
struct WireResponse { ... };  // 32B fixed POD frame (ack / fill report)
matching::NewOrder toNewOrder(const WireRequest&);

template<class T> class FrameAssembler {       // pure stream -> frames
  template<class Sink> void feed(std::span<const std::byte>, Sink&&);
  std::size_t pending() const;
};

class EpollServer {
  bool start(std::uint16_t port);              // 0 = ephemeral; port() reads back
  template<class Handler> int pollOnce(int timeoutMs, Handler&&);  // one epoll batch
  void close();
};
```

## Design (see [[ADR-0008-epoll-gateway-fixed-frames]])
- Fixed-size POD frames → framing is "have sizeof(T) bytes?"; decode = memcpy.
- One `FrameAssembler<WireRequest>` per connection handles partial/coalesced reads.
- `socket(SOCK_NONBLOCK)` + `accept4` + `TCP_NODELAY` + level-triggered `EPOLLIN`.

## Test status (TDD — 10 tests green)
- [x] Protocol frame sizes + `toNewOrder` translation.
- [x] FrameAssembler: single, multiple-in-one, split-across-feeds,
      byte-at-a-time, trailing-partial-buffered.
- [x] **Loopback integration**: real epoll server, client round-trips an order;
      and a frame split across two writes reassembles correctly.

## Latency budget
Target ≤ 150 ns parse/deserialize. See [[Latency-Log]].

## Next steps
- Wire `pollOnce` handler to `Engine::submit` (route orders → exec reports).
- Forward to the matching shard via [[SPSC-Ring]] instead of inline handling.
- Edge-triggered epoll + drain; `EPOLLOUT` backpressure for `writeAll`.
- Canonical little-endian wire encode.

## Links
- ADR: [[ADR-0008-epoll-gateway-fixed-frames]]
- Downstream: [[Risk-Engine]] → [[Matching-Engine]] → [[Engine]]
- Diagram: [[System-Overview]], [[Order-Lifecycle-Sequence]]
