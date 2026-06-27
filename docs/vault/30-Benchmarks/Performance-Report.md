---
title: "Performance Report — Release (-O3 -march=native)"
type: benchmark
tags: [benchmark, perf/latency, perf/throughput, report]
status: active
component: all
cpu: "Intel Core i9-12900K"
build_flags: "-O3 -march=native -DNDEBUG -std=c++2b (GCC)"
updated: 2026-06-21
---

# Performance Report — Release (-O3 -march=native)

First optimized measurement pass (Phase 16). Host: **Intel Core i9-12900K**,
GCC, `-O3 -march=native -DNDEBUG`. Single-threaded micro-benchmarks (Google
Benchmark). Note: the benchmark *harness* lib was Debug, but the measured loop
bodies are fully optimized; numbers are uncontended (no core pinning in the
sandbox), so production with `isolcpus` would tighten the tails.

## Results

| Path | Latency | Notes |
|---|---:|---|
| `Price` compare | **0.22 ns** | ~1 cycle; branch-free int64 (ADR-0001) |
| `Quantity` decrement | **0.22 ns** | one cycle |
| **SpscRing** push+pop (same core) | **1.26 ns** | wait-free inter-stage handoff (ADR-0002) |
| **MpmcRing** push+pop (uncontended) | **11.4 ns** | CAS cost; fan-in only (ADR-0012) |
| OrderBook rest + cancel | **27.1 ns** | flat index + bitmask (ADR-0014/0015) |
| OrderBook rest + match + trade | **35.8 ns** | a full execution + trade emit |
| **Engine submit (end-to-end)** | **279 ns** | ring→risk→match→event log→MD→ring; **3.59 M orders/s** |

## Debug → Release (same code, same machine)

| Bench | Debug | Release | Speedup |
|---|---:|---:|---:|
| SpscRing round-trip | 19.8 ns | 1.26 ns | ~16x |
| OrderBook rest+cancel | ~328 ns | 27.1 ns | ~12x |
| Engine submit | ~279 ns* | 279 ns | — |

\* The earlier ~992 ns "1.0 M ord/s" worker figure was Debug; Release single-step
submit is 279 ns / 3.59 M ord/s.

## Budget reconciliation (vs the Phase-0 provisional split)

The Phase-0 target was a sub-µs wire-to-wire budget (~700 ns) with the matching
engine allotted ~300 ns. Measured:
- **Matching stage**: ~27–36 ns — **~10x under** its 300 ns budget.
- **Inter-stage handoff** (SpscRing): ~1.3 ns — negligible vs the 50–100 ns
  allotted to ring handoffs.
- **Full in-process submit** (risk+match+persist+MD): **279 ns** — under the
  whole 700 ns budget *before* adding the network leg.

The two Phase-0 unknowns that dominated the budget — gateway parse (~150 ns) and
the network itself — are the remaining real costs; the compute pipeline is far
cheaper than provisioned. The sub-microsecond design goal is **met** for the
in-process path with comfortable headroom.

## Caveats / next measurements
- Uncontended, unpinned sandbox: real cross-core SpscRing latency and tail
  percentiles (p99/p99.9) need a pinned `isolcpus` box + `perf`.
- The 279 ns submit includes occasional `EventLog` buffer growth (amortized
  resize); a pre-sized/ring-backed log removes that tail.
- LTO not applied (compile-time limits here); expect a few % more.

## Links
- [[Latency-Log]] · [[ADR-0017-measurement-pass]]
