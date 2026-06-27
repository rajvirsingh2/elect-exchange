---
title: "ADR-0005: Inline O(1) risk gate; self-trade prevention at the match point"
type: adr
tags: [adr, status/accepted, risk, matching, perf/latency]
status: accepted
decision: "Account limits checked in an inline O(1) RiskEngine before the book; STP enforced in the matcher per maker."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0005: Inline O(1) risk gate; self-trade prevention at the match point

## Context
Two distinct controls are often lumped as "risk": (a) account limits (size,
position, credit, rate) that depend only on per-account state, and (b)
self-trade prevention (STP), which depends on knowing the resting maker's owner.
They want different homes.

## Decision
- **Account limits → `exchange::risk::RiskEngine`, inline before the matcher.**
  `check(NewOrder)` is pure and O(1): a flat-hash lookup plus integer compares
  for quantity/price validity, max order size, projected net position vs
  long/short caps, projected open notional vs credit cap, and open-order rate.
  A reject short-circuits before the book is touched — cheapest place to shed
  bad flow, and it protects book cache locality. State (position, exposure,
  open-order count) is kept current via `onResting`/`onFill`/`onCancel`.
- **STP → enforced in the matcher**, per maker, as it is dequeued. Only there
  is `maker.client == taker.client` known exactly and in O(1). `OrderBook` gains
  a `SelfTradePolicy`: `None` (raw matching), `CancelResting` (drop the
  same-client maker, keep matching others), `CancelAggressor` (stop and cancel
  the incoming remainder).

## Why not put STP in the risk gate?
Detecting a self-cross pre-trade needs the account's best *opposite* resting
price, i.e. a second book inside risk — extra state that can drift from the
matcher's truth. Deciding at the dequeue point is exact, allocation-free, and
single-sourced.

## Consequences
- Positive: clean separation; both paths O(1); risk reject avoids book work;
  STP is exact and policy-driven.
- Negative / accepted: RiskEngine state must be fed lifecycle events by the
  sequencer (it mirrors position/exposure, doesn't own the book). `check()` is
  conservative (assumes full fill AND rest) — may reject an order that would
  not actually have rested; acceptable for a pre-trade gate.
- Follow-up: notional uses int64 `price*qty` (overflow risk at extreme values —
  move to int128 or scaled units); decrement-and-cancel STP variant.

## Benchmarks / evidence
10 `RiskEngine` tests (each limit dimension + lifecycle state) and 5 STP tests
in the matcher (each policy, different-client pass-through, skip-own-then-match).
A verification hang caught a real bug: the match loop now also halts on the STP
abort flag. → [[Latency-Log]].
