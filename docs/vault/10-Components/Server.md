---
title: "Server (Gateway↔Engine bridge)"
type: component
component: server
tags: [component, server, net, status/active, phase/8]
status: active
owner: Rajvir
updated: 2026-06-21
depends_on: ["[[Gateway]]", "[[Engine]]"]
---

# Server (Gateway↔Engine bridge)

## Responsibility
Connect the wire protocol to the matching engine: decode a `WireRequest`, drive
`Engine::submit`/`cancel`, and return a `WireResponse`. The capstone seam that
turns the components into a reachable exchange.

## Public interface (implemented)
```cpp
template <class EngineT>
class OrderEntryHandler {
  explicit OrderEntryHandler(EngineT& engine);
  gw::WireResponse operator()(const gw::WireRequest&);  // plug into pollOnce
};
```
Production server loop is exactly:
```cpp
OrderEntryHandler<Engine<NL,MO>> handler{engine};
while (running) server.pollOnce(timeoutMs, handler);
```

## Status mapping (`WireStatus`)
`0` accepted · `1..7` mirror `risk::Decision` · `20/21/22` price-band / dup-id /
book-full · `30` cancel-failed · `40` unknown message.

## Threading (see [[ADR-0009-gateway-engine-wiring]])
Single-threaded reactor today (handler touches Engine only on the poll thread).
Production splits into gateway thread → inbound [[SPSC-Ring]] → pinned matching
thread → reply ring; the handler is that seam.

## Test status (TDD — 4 tests green)
- [x] Handler over a real Engine: resting accept, crossing fill, risk-reject code.
- [x] **Full loopback**: client rests an ask + buys through it over TCP, gets the
      fill back; engine MD volume + both client positions reflect the trade.

## Next steps
- Split the inline handler into inbound/reply [[SPSC-Ring]]s + pinned threads.
- A long-running networked `main` (the test shows the exact loop).

## Links
- ADR: [[ADR-0009-gateway-engine-wiring]]
- Bridges: [[Gateway]] ↔ [[Engine]]
- Diagram: [[System-Overview]], [[Order-Lifecycle-Sequence]]
