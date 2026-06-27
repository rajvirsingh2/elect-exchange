---
title: "Bench: <what> @ <date>"
type: benchmark
tags: [benchmark, perf/latency]
status: active
component: matching
commit: ""             # git sha the numbers came from
preset: bench          # CMake preset used
cpu: ""                # model, pinned core(s), isolcpus?
build_flags: "-O3 -march=native -flto"
iters: 0
p50_ns: 0
p90_ns: 0
p99_ns: 0
p999_ns: 0
throughput_mops: 0
updated: <% tp.date.now("YYYY-MM-DD") %>
---

# Bench: <what> @ <date>

## Setup
- Hardware, core pinning (`taskset`/`isolcpus`), turbo/SMT state, governor.
- Workload: message mix, book depth, warm vs cold cache.

## Method
- Tool: Google Benchmark / rdtscp loop. Timer source. Clock overhead subtracted?

## Results
| Metric | Value (ns) |
|---|---|
| p50 | `= this.p50_ns` |
| p99 | `= this.p99_ns` |
| p99.9 | `= this.p999_ns` |

## Analysis
- Bottleneck (cache miss / branch mispredict / contention?). `perf stat` counters.

## Actions
- [ ] Optimization to try next, with hypothesis.
