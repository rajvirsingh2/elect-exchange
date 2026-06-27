---
title: "System Overview"
type: diagram
tags: [diagram, hft, status/draft, phase/0]
status: draft
updated: 2026-06-21
---

# System Overview

Decoupled components connected by **lock-free SPSC/MPMC rings**, not shared
locks — each stage owns its cache lines to avoid false sharing and contention.
Single-writer hot path; fan-out (market data, persistence) happens off the
critical path.

```mermaid
flowchart LR
    subgraph Clients
        C1([Trader / Algo])
    end

    subgraph Edge["Gateway thread(s)"]
        GW["TCP Gateway<br/>epoll, non-blocking<br/>zero-copy deserialize"]
    end

    subgraph Hot["Matching thread (pinned core)"]
        RV["Risk & Validation<br/>O(1) inline checks"]
        ME["Matching Engine<br/>price-time priority<br/>array of levels + intrusive FIFO"]
    end

    subgraph Fanout["Downstream (off hot path)"]
        EL["Event Log<br/>append-only binary<br/>sequential I/O"]
        MD["Market Data Publisher<br/>L1 / L2 / VWAP<br/>lock-free broadcast"]
        PG[("PostgreSQL<br/>post-trade analytics")]
    end

    C1 -- "NEW_ORDER (TCP)" --> GW
    GW -- "SPSC ring" --> RV
    RV -- "validated order" --> ME
    RV -. "ORDER_REJECTED" .-> GW

    ME -- "TRADE / ACK events (SPSC)" --> EL
    ME -- "book deltas (SPSC)" --> MD
    ME -- "ACK / fills" --> GW

    EL -- "batch / async" --> PG
    MD -- "UDP / WebSocket" --> C1
    GW -- "exec reports (TCP)" --> C1

    classDef hot fill:#3a1f1f,stroke:#e06c6c,color:#fff;
    classDef edge fill:#1f2a3a,stroke:#6ca0e0,color:#fff;
    classDef fan fill:#1f3a2a,stroke:#6ce0a0,color:#fff;
    class RV,ME hot;
    class GW edge;
    class EL,MD,PG fan;
```

## Threading & data-flow rules
- **One writer per ring.** Gateway→Risk and Matching→{MD,Log} are SPSC; the
  ingress aggregator (multiple gateways → one matching thread) is MPMC.
- **Hot path is allocation-free.** Object pools + pre-sized rings; no `malloc`,
  no locks, no syscalls between parse and match.
- **Persistence & market data are consumers**, never block the matcher — if a
  ring fills, apply backpressure at the edge, never stall matching.
- **Core pinning:** matching thread pinned to an isolated core (`isolcpus`),
  gateways on sibling cores, MD/log on separate cores.

## Component notes
[[Matching-Engine]] · [[Risk-Engine]] · [[Gateway]] · [[Market-Data-Publisher]]
· [[Persistence]] — and the event contract in [[Events]].
