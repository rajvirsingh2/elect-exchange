---
title: "Order Lifecycle — LIMIT_BUY Sequence"
type: diagram
tags: [diagram, matching, risk, gateway, status/draft, phase/0]
status: draft
updated: 2026-06-21
---

# Order Lifecycle — LIMIT_BUY Sequence

End-to-end path of one `LIMIT_BUY` from TCP ingress through validation, risk,
matching, and out to the event log + market data. Annotated with the
provisional per-stage latency budget from [[Latency-Log]].

```mermaid
sequenceDiagram
    autonumber
    participant C  as Client (TCP)
    participant GW as Gateway (epoll)
    participant RV as Risk & Validation
    participant ME as Matching Engine
    participant EL as Event Log
    participant MD as Market Data

    C->>GW: LIMIT_BUY bytes (sym, px, qty, tif)
    Note over GW: epoll readable → recv into ring buffer<br/>zero-copy view over frame (~150 ns)

    GW->>RV: NewOrder{client, sym, BUY, px, qty} (SPSC)
    Note over RV: O(1) inline checks (~100 ns)<br/>• syntactic / symbol valid<br/>• self-trade guard<br/>• credit / margin / position limit

    alt rejected
        RV-->>GW: ORDER_REJECTED{reason}
        GW-->>C: exec report: REJECTED
    else accepted
        RV->>ME: validated NewOrder

        Note over ME: lookup book[sym]; walk ask side<br/>price-time priority (~300 ns)

        alt marketable (buy px ≥ best ask)
            loop while qty>0 and px ≥ best ask
                ME->>ME: match vs resting maker (FIFO)
                ME->>EL: TRADE_EXECUTED{maker,taker,px,qty} (SPSC append)
                ME->>MD: book delta + trade tick (SPSC)
            end
        end

        opt remainder qty > 0
            ME->>ME: rest order at level px (intrusive FIFO tail)
            ME->>EL: ORDER_ACCEPTED{order_id} (resting)
            ME->>MD: L2 add at px
        end

        ME-->>GW: ACK + fills
        GW-->>C: exec report: ACCEPTED / FILLED
    end

    Note over EL: append-only, sequential I/O →<br/>async batch to PostgreSQL (off hot path)
    Note over MD: lock-free broadcast L1/L2/VWAP →<br/>UDP / WebSocket (off hot path)
```

## Critical-path notes
- Steps inside the `alt accepted` → matching block are the **hot path**; every
  cross-actor arrow there is an SPSC ring handoff, never a lock or syscall.
- `EL` and `MD` arrows are **enqueue-and-return**: the matcher does not wait for
  disk or network. Durability/visibility complete asynchronously.
- Rejections short-circuit before the matcher — risk is the cheapest place to
  shed bad flow, protecting book cache locality.

## Related
[[System-Overview]] · [[Matching-Engine]] · [[Events]]
