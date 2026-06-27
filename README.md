# Elect Exchange

An **ultra-low-latency electronic trading exchange**, built from scratch in modern
**C++23**. It accepts orders over TCP, matches them with **price-time priority** on a
pinned, lock-free matching thread, persists every event to a replayable log, and
publishes live market data — with a **measured ~279 ns end-to-end matching path
(≈3.6 M orders/sec)** on an Intel i9-12900K.

> Built test-first (TDD) across 16 incremental phases. Every significant design
> choice is recorded as an Architecture Decision Record (ADR) in `docs/vault/`.

---

## Highlights

- **Sub-microsecond compute path.** Risk → match → persist → market-data, measured
  end-to-end at **279 ns** (Release `-O3 -march=native`).
- **Lock-free, allocation-free hot path.** Wait-free SPSC rings between stages
  (~1.3 ns handoff), a bounded MPMC ring for ingress fan-in, an open-addressing
  order index, and an array-of-levels order book — no `malloc`, no locks, no
  pointer-chasing while matching.
- **Single-writer per book, scaled by sharding.** One pinned matching thread owns
  each symbol's book; many instruments run in parallel across cores.
- **Event-sourced.** An append-only binary log is the source of truth; full state
  is a deterministic replay.
- **No external frameworks** on the hot path — raw Linux `epoll`/TCP, fixed-size
  binary frames, hand-written lock-free primitives.

### Measured performance (Release, Intel i9-12900K, GCC `-O3 -march=native`)

| Path | Latency |
|---|---:|
| `Price` / `Quantity` operation | **0.22 ns** (≈1 cycle) |
| SPSC ring push+pop (inter-stage handoff) | **1.26 ns** |
| MPMC ring push+pop (ingress fan-in) | 11.4 ns |
| Order book: rest + cancel | **27 ns** |
| Order book: rest + match + trade | **36 ns** |
| **Engine submit, end-to-end** (ring → risk → match → log → market-data → reply) | **279 ns — 3.59 M orders/sec** |

(Uncontended, unpinned sandbox numbers; tail latencies on isolated cores will be
covered by a future `perf` pass. See `docs/vault/30-Benchmarks/Performance-Report.md`.)

---

## What it is (and isn't)

It **is** a complete, working matching engine and exchange core: order entry over
the network, a real price-time-priority limit order book with self-trade
prevention, pre-trade risk checks, durable event logging with replay, live L1/L2/
VWAP market data, and the lock-free threading to run it fast across cores.

It **is not** a trading venue you should connect real money to. It's an
engineering project demonstrating HFT-grade systems design. There is no
authentication, no settlement, no regulatory layer, and risk is currently
per-shard (see "Known limitations").

---

## How it works

### The order lifecycle

```
                                   ┌─────────────────────────────────────────────┐
   client          gateway thread  │            matching thread (pinned)         │
   (TCP)              (epoll)       │                                             │
     │   WireRequest    │           │                                             │
     ├─────────────────►│ decode    │                                             │
     │   (48-byte frame)│ frame     │                                             │
     │                  ├───push────►  inbound SpscRing/MpmcRing                   │
     │                  │           │       │ pop                                 │
     │                  │           │       ▼                                     │
     │                  │           │   1. Risk gate  (O(1): size/position/credit)│
     │                  │           │       │ accept                              │
     │                  │           │       ▼                                     │
     │                  │           │   2. Order book match (price-time + STP)    │
     │                  │           │       ├──► Event log  (NEW_ORDER, TRADE…)    │
     │                  │           │       ├──► Market data (L1/L2/VWAP)          │
     │                  │           │       └──► Risk position update              │
     │                  │ ◄──push───┤   3. WireResponse (status, filled, resting) │
     │   WireResponse   │ pop reply │                                             │
     │ ◄────────────────┤ writeTo   │                                             │
     │   (32-byte frame)│ fd        │                                             │
                                    └─────────────────────────────────────────────┘
```

1. **Gateway** (`epoll`, non-blocking TCP) reads bytes, reassembles fixed-size
   `WireRequest` frames, and pushes them — tagged with the connection id — onto a
   lock-free ring. It never touches the engine directly.
2. **Matching thread** (pinned to an isolated core) drains the ring and, per order:
   runs the **O(1) risk gate** (reject short-circuits before the book is touched),
   **matches** against the price-time order book (with optional self-trade
   prevention), and fans each fill out to the **event log**, **market-data** view,
   and **risk position** tracker.
3. The **reply** (filled/resting quantities, status) is pushed back onto a ring; the
   gateway drains it and writes the `WireResponse` to the originating socket.

Every stage hands off through a **wait-free SPSC ring** (one producer, one
consumer); the only place that uses a heavier **MPMC** ring is the genuine fan-in
of *many* gateway threads into *one* matcher.

### The order book (the core)

- **Array of price levels** indexed by `(price_ticks − band_floor)` → O(1) access,
  no tree walk. Price is fixed-point `int64` ticks (floating point is banned on the
  hot path for determinism).
- **Intrusive FIFO per level** over a **pre-allocated order pool** → time priority
  with zero per-order allocation.
- **Best bid/ask advance** via a per-side **bitmask summary** (`ctz`/`clz`) — O(1)
  even on sparse books.
- **O(1) cancel** via a flat open-addressing `id → slot` index (no `unordered_map`,
  no allocation, backward-shift deletion).

---

## Repository layout

```
Elect Exchange/
├── CMakeLists.txt            # root build: options, module wiring
├── CMakePresets.json         # dev (Debug+ASan) · bench (Release+native+LTO) · relwithdebinfo
├── cmake/                    # CompilerWarnings, CompilerOptions, Dependencies (FetchContent)
├── libs/
│   ├── core/                 # Price/Quantity/Side/ids · SpscRing · MpmcRing · FlatHashIndex
│   ├── matching/             # price-time order book + self-trade prevention
│   ├── risk/                 # O(1) pre-trade risk gate (limits)
│   ├── persistence/          # append-only binary event log + replay
│   ├── marketdata/           # L1 / L2 depth / VWAP aggregator
│   ├── engine/               # orchestrator: risk → match → log + market-data
│   ├── gateway/              # epoll TCP server · wire protocol · frame assembler
│   ├── server/               # WireRequest ↔ Engine bridge (handler)
│   └── runtime/              # threading: affinity · MatchingWorker · ThreadedExchange · ShardedMatcher
├── apps/
│   ├── exchange_server/       # in-process demo (canned order flow)
│   ├── exchange_gateway/      # elect_gateway — long-running networked server
│   ├── order_client/          # order_client — interactive TCP client
│   ├── elect_replay/          # elect_replay — rebuild state from a log file
│   ├── elect_load/            # elect_load — TCP load generator / throughput
│   └── elect_watch/           # elect_watch — live market-data stream subscriber
├── benchmarks/               # Google Benchmark micro-benchmarks
├── tools/                   # web_bridge.py — browser/CSV front end (Python stdlib)
└── docs/vault/               # Obsidian knowledge base: ADRs, component notes, diagrams, perf report
```

Each `libs/<module>` is a decoupled CMake target; dependencies form a clean acyclic
graph (`core` at the base, nothing depends upward). See
`docs/vault/00-Architecture/Architecture-Audit.md`.

---

## Prerequisites

- **CMake ≥ 3.24** and **Ninja**
- A **C++23** compiler — Clang (default in the presets) or GCC ≥ 11
- **Linux** (the gateway uses `epoll`; the threading layer uses `pthread` affinity)
- GoogleTest and Google Benchmark are fetched automatically (pinned) via CMake
  `FetchContent` — no manual install.

---

## Build, test, and run

The project ships three CMake presets:

| Preset | Build type | Use for |
|---|---|---|
| `dev` | Debug + ASan/UBSan | day-to-day development & running tests |
| `bench` | Release + `-march=native` + LTO | benchmarks / real latency numbers |
| `relwithdebinfo` | RelWithDebInfo | profiling with `perf` |

### 1. Build and run the test suite (dev)

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev            # 99 tests
```

### 2. Run the demo exchange

The demo wires the full engine in-process, submits a small order flow, and prints
the resulting top-of-book, VWAP, positions, and replayable event count:

```bash
./build/dev/bin/exchange_server
```

Expected output:

```
=== Elect Exchange — demo run ===
best bid : 1.0150 x 10
best ask : 1.0200 x 30
last px  : 1.0100 x 50
volume   : 50
VWAP     : 1.010000
client1 pos: -50   client2 pos: 50
event log records: 9 (replayable)
```

### Run it live — networked server + client (two terminals)

The real, runnable exchange: a long-running gateway that listens on TCP, plus an
interactive client you type orders into.

**Terminal 1 — start the exchange (4 symbol shards, one matching thread each):**

```bash
./build/dev/bin/elect_gateway 9000
# === Elect Exchange — listening on port 9000 ===
# shards: 4  (symbol routes to shard = symbol % 4)
# accounts: clientId 1..16   price band: 0.0000 .. 1.6383
```

Different symbols match in **independent books on separate cores** — e.g. trade
symbol 1 and symbol 2 at once and `book 1` / `book 2` show separate L1. Each
shard's event log is written to `<logbase>.<n>` on shutdown.

**Terminal 2 — connect and trade:**

```bash
./build/dev/bin/order_client 127.0.0.1 9000
> new 7 sell 1.0100 50 1        # client 1 rests an ask
  id=1  ACCEPTED  filled=0  resting=50
> new 7 buy 1.0150 50 2         # client 2 buys through it
  id=2  ACCEPTED  filled=50  resting=0
> new 7 buy 1.0000 30 3         # rests a bid
  id=3  ACCEPTED  filled=0  resting=30
> book 7                        # L2 depth + VWAP
  symbol 7  (vol 0  vwap 0)
    ----
    BID 1 x 30
    (no trades yet)
> cancel 3 7 buy 1.0000 30 3    # pull it
  id=3  ACCEPTED  filled=0  resting=0
> status                       # server stats
  server: up 12s, 4 shards
    orders received : 3   accepted : 2   rejected : 1
> quit
```

Commands:

```
new    <symbol> <buy|sell> <price> <qty> [clientId] [orderId] [gtc|ioc|fok]
         time-in-force: gtc (default, rest remainder) | ioc (cancel remainder)
                        | fok (fill the whole size or reject with no trades)
cancel <orderId> <symbol> <buy|sell> <price> <qty> [clientId]
book   <symbol>                              # L2 depth (top-5/side) + VWAP + last
status                                       # server stats (orders, accept/reject, uptime)
```

Orders flow over a real TCP socket → gateway thread → lock-free ring → pinned
matcher → risk → match → fill report back. `Ctrl-C` stops the server. (Demo
config: one symbol shard, accounts 1–16, prices 0.0000–1.6383.)

### Global (cross-symbol) credit limit

A per-client open-notional cap enforced *across all shards* — so a client can't
over-leverage by spreading orders over many symbols. Lock-free (atomic reserve),
set via the 3rd server arg:

```bash
./build/dev/bin/elect_gateway 9000 events 30000   # 30000-tick credit/client
# client 1, price 1.0000 (=10000 ticks), qty 1 -> 10000 notional each:
> new 1 buy 1.0000 1     ACCEPTED      # 10000 used
> new 2 buy 1.0000 1     ACCEPTED      # 20000  (different symbol/shard)
> new 3 buy 1.0000 1     ACCEPTED      # 30000  (at the cap)
> new 5 buy 1.0000 1     REJECT:credit-limit   # would exceed -> blocked before the book
```

(Reserved credit is released as orders fill or cancel via the reply path;
passive maker fills releasing credit needs matcher fill-feedback — a noted TODO.)

### Live market-data stream (push, not poll)

`elect_watch` subscribes to a symbol and the server **pushes** a fresh depth
snapshot every time that book changes — a real market-data feed. Run it in a
third terminal while someone trades:

```bash
./build/dev/bin/elect_watch 127.0.0.1 9000 3      # stream symbol 3
# ... another client sends: new 3 sell 1.05 8 ; new 3 buy 1.00 10 ...
# the watcher prints, live, with no polling:
#   --- symbol 3   ASK 1.05 x 8
#   --- symbol 3   ASK 1.05 x 8   BID 1 x 10
#   --- symbol 3   ASK 1.05 x 13  BID 1 x 10
```

It's a receive-only connection, so the stream is pure snapshot frames (no mixed
framing). The matcher only builds broadcasts when a symbol actually has
subscribers (a per-shard atomic gate — zero cost when nobody is watching); the
gateway fans each one out to that symbol's subscribers.

### Durability & replay (event sourcing)

The server writes its append-only event log to disk on shutdown; a separate tool
rebuilds state from that file alone — no engine, no book.

```bash
./build/dev/bin/elect_gateway 9000 events.bin     # logs to events.bin on Ctrl-C
# ... trade via order_client, then Ctrl-C the server ...
#   wrote 6 event records to events.bin

./build/dev/bin/elect_replay events.bin
#   === replay events.bin ===
#   records      : 6
#     new orders : 3
#     trades     : 1  (volume 50)
#   reconstructed positions:
#     client 1 : -50
#     client 2 : 50
```

Positions are folded back purely from the recorded `NEW_ORDER` + `TRADE_EXECUTED`
events — the log is the source of truth.

### Load testing (throughput over the wire)

`elect_load` fires many random orders at a running server and reports real
network throughput (uses a bounded in-flight window so it never deadlocks):

```bash
./build/dev/bin/elect_gateway 9000 events 100000000000000   # big credit so orders accept
./build/dev/bin/elect_load 127.0.0.1 9000 50000 7 1
#   done: 50000 orders in 4.064 s
#     throughput : 12303 orders/sec        (Debug, loopback, single connection)
#     round-trip : 81.278 us/order
#     accepted   : 45775   rejected : 4225 (book-full from random resting orders)
```

(This measures the end-to-end socket path; the matching engine itself is ~36 ns
— see the Performance Report. Release + batching + multiple connections go far
higher.)

After the throughput run, `elect_load` also fires a sequential ping-pong sample
(one order, wait for the ack, repeat) and prints a per-order **round-trip
latency histogram**:

```bash
./build/dev/bin/elect_load 127.0.0.1 9000 50000 7 1
#   ... throughput report above ...
#   round-trip latency over 2000 ping-pong orders (us):
#     min 28.4  p50 41.0  p99 95.2  p99.9 180.6  max 240.1  mean 46.8
```

Two important caveats about that socket round-trip number:

- It is dominated by the **gateway poll granularity and OS scheduling**, not by
  matching. The gateway uses a 1 ms epoll wait; a production HFT gateway
  busy-polls on a dedicated, isolated core to reach single-digit microseconds.
- The **engine** latency is what the design optimizes, and it is measured
  separately by the Google Benchmark suite (no sockets, no scheduler noise):

| Path | Latency | Notes |
|------|---------|-------|
| SpscRing push+pop | **1.26 ns** | wait-free inter-stage handoff |
| OrderBook rest + cancel | **27 ns** | array-of-levels + intrusive FIFO |
| OrderBook rest + match + trade | **36 ns** | the hot path |
| Engine submit (end-to-end) | **279 ns** | risk → match → event log → MD; **3.59 M orders/s** |

(Release, `-O3 -march=native`, i9-12900K — see
`docs/vault/30-Benchmarks/Performance-Report.md` and ADR-0017. Run the engine
percentiles yourself with `./build/bench/bin/runtime_bench`.)

### A web UI — type orders or upload a CSV (no terminal needed)

Prefer clicking to typing? `tools/web_bridge.py` is a tiny, dependency-free
(Python stdlib only) bridge that serves a web page and translates HTTP/JSON/CSV
into the exchange's binary frames. A browser can't speak the raw TCP protocol —
this sits in the middle.

```bash
./build/dev/bin/elect_gateway 9000 events 100000000000000   # 1. the engine
python3 tools/web_bridge.py                                  # 2. the bridge -> http://127.0.0.1:8080
#                                                            # 3. open that URL
```

The page lets you place a single order (symbol / side / price / qty / time-in-force
/ client), **upload a CSV batch** of orders (`symbol,side,price,qty[,tif][,client]`
— see `tools/sample_orders.csv`), and watch the live order book + server stats.
It also exposes a small JSON API if you'd rather script it:

```bash
curl -X POST localhost:8080/api/order -d '{"symbol":1,"side":"buy","price":1.05,"qty":50,"tif":"ioc"}'
curl -X POST localhost:8080/api/upload --data-binary @tools/sample_orders.csv
curl "localhost:8080/api/book?symbol=1"
```

See `tools/README.md` for details. The packing is verified byte-for-byte against
the C++ `WireRequest` struct.

### 3. Build and run the benchmarks (release)

```bash
cmake --preset bench
cmake --build --preset bench
./build/bench/bin/core_bench         # ring + core-type micro-benchmarks
./build/bench/bin/matching_bench     # order-book operations
./build/bench/bin/runtime_bench      # full submit path through the worker
```

### Using GCC instead of Clang

The presets default to `clang++`. To build with GCC, override the compiler:

```bash
cmake --preset dev -DCMAKE_CXX_COMPILER=g++
cmake --build --preset dev
```

(If your GCC predates full `-std=c++23` naming, pass `-DCMAKE_CXX_FLAGS=-std=c++2b`.)

---

## Connecting over TCP (the real path)

The gateway speaks a fixed-size binary protocol — every request is a 48-byte
`WireRequest`, every reply a 32-byte `WireResponse` (see
`libs/gateway/include/exchange/gateway/protocol.hpp`). A client:

1. opens a TCP socket to the gateway,
2. writes one or more packed `WireRequest` frames (new order / cancel, carrying
   symbol, side, price ticks, quantity, ids),
3. reads back one `WireResponse` per request (status code + filled/resting qty).

The end-to-end socket path — client → gateway thread → ring → pinned matcher →
ring → reply — is exercised by `libs/runtime/tests/threaded_exchange_test.cpp`,
and multi-gateway fan-in / multi-symbol sharding by the other `runtime` tests.

---

## Design decisions (ADRs)

Every major choice is documented in `docs/vault/40-ADRs/`:

| ADR | Decision |
|---|---|
| 0001 | Fixed-point `int64` tick prices (no floating point on the hot path) |
| 0002 | Wait-free SPSC ring as the inter-stage handoff |
| 0003 | Array-of-levels order book with intrusive FIFO |
| 0004 | Event-sourcing via an append-only fixed-layout log |
| 0005 | Inline O(1) risk gate; self-trade prevention at the match point |
| 0006 | Market data as a delta-driven view on its own thread |
| 0007 | Single-shard `Engine` orchestrator as the threading seam |
| 0008 | epoll gateway with fixed-size binary frames |
| 0009 | Gateway ↔ Engine wiring via a handler bridge |
| 0010 | Thread-per-stage with SPSC handoff and core pinning |
| 0011 | Three-thread assembly (gateway ⇄ matcher over rings) |
| 0012 | Bounded MPMC ring for multi-gateway ingress |
| 0013 | MPMC ingress integration (many gateways, one matcher) |
| 0014 | Bitmask summary for O(1) best-price advance |
| 0015 | Flat open-addressing index for `id → slot` |
| 0016 | Symbol sharding for horizontal scale-out |
| 0017 | First optimized measurement pass |

For broader reading, open `docs/vault/` as an [Obsidian](https://obsidian.md)
vault — it has the architecture diagrams, per-component notes, the event-schema
catalog, the latency log, and the performance report.

---

## Project status

**Complete and measured.** The full path runs end-to-end over TCP; the matching
core is allocation-free and pointer-chase-free; many gateways fan into matchers;
many symbols shard across cores; and the in-process pipeline is measured at 279 ns.
**99 functional tests** plus a benchmark suite, all green under strict warnings.

### Known limitations / future work

- **Risk is per-shard** — a cross-symbol *global* credit limit needs a shared risk
  service (per-symbol limits work today).
- **Tail latencies** (p99/p99.9) need a pinned `isolcpus` box + `perf`; current
  numbers are median, uncontended.
- Smaller items: edge-triggered `epoll` + `EPOLLOUT` backpressure, a `conn=fd`
  generation counter, canonical little-endian wire encoding, a Postgres analytics
  sink, and moving price-band validation into the risk stage.

---

## License

Engineering / educational project. No warranty; not for production trading.
