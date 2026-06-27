# What Is Elect Exchange? (Plain-English Overview)

## In one sentence

**Elect Exchange is the "engine room" of a stock/crypto exchange** — the software
that takes buy and sell orders from many people, matches them into trades fairly
and incredibly fast, keeps a permanent record, and shows everyone the live market.

It is the same *kind* of system that sits at the heart of Nasdaq, the New York
Stock Exchange, Binance, or Coinbase — just built from scratch, cleanly, to learn
and demonstrate how it actually works.

---

## What problem does it solve?

When you buy a stock or a coin, your "buy" order has to **meet a matching "sell"
order** from someone else. A real exchange might receive **millions of orders per
second** and must decide, for each one, instantly and fairly:

- Is there someone willing to sell at your price? → **match them into a trade.**
- If not → **remember your order** until a match arrives.
- Who goes first when prices are equal? → **whoever was there first** (fairness).
- Did you blow past your risk limit? → **reject before any harm.**

Doing this in **well under a millionth of a second per order**, without ever
losing or mis-ordering anything, is the hard problem. That's what this is.

---

## How it works (the journey of one order)

Imagine you type: *"Buy 100 of symbol 7 at $1.05."*

1. **It travels over the network** (TCP) to the exchange's front door — the
   **gateway**.
2. The gateway hands it to the **matching engine** running alone on a dedicated
   CPU core (so nothing slows it down).
3. **Risk check** (instant): are you within your limits? If not, rejected here.
4. **Matching**: the engine looks at the **order book** (everyone's resting sell
   orders) and fills yours against the best prices, oldest-first. Any leftover
   "rests" in the book waiting for a future match.
5. The trade is **written to a permanent log** (so nothing is ever lost), the
   **live market data updates** (best prices, depth, volume), and a **confirmation
   flies back to you** over the network.

All of that — steps 3 to 5 — measured at about **279 billionths of a second**.

---

## What you can actually do with it (today)

It's a **runnable program**, not just code. You start the exchange in one terminal
and connect a client in another, then type orders by hand:

```
new 7 buy 1.05 100       → place an order
cancel 12 7 buy 1.05 100 → pull an order back
book 7                   → see the live market (depth ladder + VWAP)
```

And it really runs end to end over a network socket:

- **Many instruments at once** — different symbols match in parallel on different
  CPU cores ("sharding"), exactly like a real venue listing many stocks.
- **A live market view** — ask for any symbol's order book and see the top price
  levels on each side, the last trade, traded volume, and VWAP.
- **Crash-proof records** — every order and trade is written to a log file; if the
  exchange stops, a separate `elect_replay` tool **rebuilds the entire state from
  that file alone**. (This is "event sourcing" — the same idea banks use so the
  ledger can always be reconstructed and audited.)
- **Risk controls** — per-symbol limits *and* a **global credit cap** that stops
  one client from over-leveraging by spreading orders across many symbols.

---

## How the pieces map to a real exchange

| This project | Real exchange equivalent |
|---|---|
| Order book (matching engine) | The core matching engine (e.g. Nasdaq INET) |
| Gateway (epoll TCP) | The order-entry gateway / FIX session handler |
| Risk engine + global credit | Pre-trade risk / credit controls |
| Event log + replay | The audit trail / drop-copy / disaster recovery |
| Market data (L1/L2/VWAP) | The market-data feed (SIP / proprietary feeds) |
| Sharding by symbol | Splitting instruments across matching partitions |
| Lock-free rings | The high-speed messaging fabric between stages |

---

## Could it be used "for real"?

The **core is real-grade**: the matching logic, the lock-free speed, the audit
log, and the risk checks are the genuine article and measured at sub-microsecond
latency. To run actual money through it you would still need the things every
regulated venue has and this intentionally does **not**: user authentication,
encryption, settlement/clearing integration, regulatory reporting, redundancy
across machines, and a security audit. Think of it as a **complete, fast,
correct exchange core** — the hardest 80% — with the operational/compliance shell
left as an exercise.

Practically, it's ideal as:

- a **learning reference** for how exchanges and HFT systems are built,
- a **matching engine** you could embed in a simulator, a game, or a paper-trading
  product,
- a **benchmark / teaching base** for low-latency C++ and lock-free programming.

---

## How to run it

```bash
cmake --preset dev && cmake --build --preset dev   # build
ctest --preset dev                                 # 113 tests, all green

# Terminal 1 — the exchange:
./build/dev/bin/elect_gateway 9000

# Terminal 2 — you, the trader:
./build/dev/bin/order_client 127.0.0.1 9000
> new 7 sell 1.05 50
> new 7 buy  1.05 50      # trades!
> book 7                  # see the market
```

See `README.md` for the full command reference, durability/replay, and the
architecture; see `docs/vault/` for the design decisions behind every choice.
