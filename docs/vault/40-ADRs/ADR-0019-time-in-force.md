---
id: ADR-0019
title: "Time-in-force: IOC and FOK order types"
status: accepted
date: 2026-06-27
decision: "Add GTC/IOC/FOK time-in-force to the book; FOK is a pre-match fillability gate, IOC simply never rests. Threaded end-to-end through the wire (a repurposed byte), the handler, and the CLI."
tags: [matching, order-types, protocol, cli]
---

# ADR-0019 — Time-in-force: IOC and FOK

## Context

The book supported only good-till-cancel (GTC) limit orders: match what crosses,
rest the remainder. Real venues also offer:

- **IOC (immediate-or-cancel)** — take whatever crosses *now*, cancel the rest.
- **FOK (fill-or-kill)** — execute the *entire* size immediately or do nothing
  at all (no partial fill, no resting, no trades).

These are core order-entry semantics, and they are pure matching-layer logic —
testable without sockets or threads.

## Decision

`matching::TimeInForce { GTC=0, IOC=1, FOK=2 }`, carried as a trailing,
defaulted field on `NewOrder` (so every existing call site compiles unchanged).

In `OrderBook::addLimit`:

- **FOK** is a *pre-match gate*. Before mutating anything, `fullyFillable()`
  walks the crossable opposite-side levels (within the limit price), summing
  resting depth and short-circuiting as soon as it reaches the order size. If
  the full quantity can't cross, return `RejectedFillOrKill` with **zero trades
  and zero book change**. This avoids any need to roll back emitted fills.
- **IOC** matches normally, then takes the early-return path instead of resting
  its remainder.
- **GTC** is unchanged.

`fullyFillable()` is read-only and allocation-free; it reuses the same
best-index bounds the matcher uses. It assumes STP is `None` (the default) —
self-trade prevention that removes liquidity mid-match is out of scope for the
FOK guarantee and is documented as such.

### End-to-end threading

- **Wire:** `WireRequest` had a 2-byte `reserved1`; it is split into
  `timeInForce` (1 byte) + `reserved1` (1 byte), so the frame stays exactly 48
  bytes (static_assert still holds). `toNewOrder()` forwards it.
- **Handler:** a new `WireStatus::RejectedFillOrKill = 23` and a `mapStatus`
  case surface a killed FOK to the client.
- **CLI:** `new <sym> <side> <price> <qty> [client] [id] [gtc|ioc|fok]`. The
  time-in-force keyword is detected among the trailing tokens in any order, so
  `new 1 buy 1.00 10 ioc` and `new 1 buy 1.00 10 7 99 fok` both parse.

## Consequences

- **Correct by construction:** FOK can never leave a partial fill, because the
  fillability check happens before any state change.
- **Zero hot-path cost for GTC/IOC:** the FOK pre-scan runs only for FOK orders.
- **Backward compatible:** defaulted `tif`, preserved frame size, additive enum
  values — no existing test or call site changed behaviour.

## Verification

- Matching unit tests (`OrderBook.Ioc*`, `OrderBook.Fok*`): IOC partial-then-drop,
  IOC no-liquidity, FOK kill leaves book intact, FOK exact full fill, FOK
  respects the limit price.
- CLI parse test (`OrderCli.ParsesTimeInForceKeyword`): default GTC, bare `ioc`,
  and `client id fok`.
- `WireRequest` `static_assert(sizeof == 48)` still passes; order_entry + runtime
  compile clean.

See [[ADR-0003-orderbook-array-of-levels]] and [[ADR-0005-self-trade-prevention]].
