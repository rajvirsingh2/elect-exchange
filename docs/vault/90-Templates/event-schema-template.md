---
title: "Schema: <EVENT_NAME>"
type: schema
tags: [schema, persistence]
status: draft
event: EVENT_NAME
event_id: 0            # stable numeric discriminator in the event log
size_bytes: 0          # fixed on-wire size (0 = variable)
alignment: 8
version: 1
updated: <% tp.date.now("YYYY-MM-DD") %>
---

# Schema: <EVENT_NAME>

## Purpose
When is this emitted, by which component, consumed by whom.

## Binary layout (little-endian, packed/aligned)
| Offset | Size | Type | Field | Notes |
|---:|---:|---|---|---|
| 0 | 2 | u16 | `msg_type` | discriminator = `event_id` |
| 2 | 2 | u16 | `version` | schema version |
| 4 | 4 | u32 | `len` | total bytes incl. header |
| 8 | 8 | u64 | `seq` | monotonic sequence no. |
| 16 | 8 | u64 | `ts_ns` | event time (TSC-derived ns) |
| … | | | | payload follows |

## Invariants
- Trivially copyable; `memcpy`-able into the append-only log (zero-copy read).
- Backwards-compatible: never reorder/resize existing fields; append + bump `version`.

## Replay semantics
How a cold replay reconstructs state from a stream of these.
