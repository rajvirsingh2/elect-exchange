---
title: "Event Catalog"
type: schema
tags: [schema, persistence, moc]
status: draft
updated: 2026-06-21
---

# Event Catalog

Append-only, immutable event log is the source of truth; state is a fold over
these. Every record shares a fixed 24-byte header (see template) then a typed
payload. `event_id` is the stable discriminator — never reused, never renumbered.

| event_id | Event | Emitted by | Payload summary | Note |
|---:|---|---|---|---|
| 1 | `NEW_ORDER` | gateway→matching | client, symbol, side, type, price, qty, tif | [[Schema-NEW_ORDER]] |
| 2 | `ORDER_ACCEPTED` | matching | order_id, ts | resting ack |
| 3 | `ORDER_REJECTED` | risk | reason code | pre-match |
| 4 | `ORDER_CANCELLED` | matching | order_id, remaining qty | |
| 5 | `TRADE_EXECUTED` | matching | maker_id, taker_id, price, qty | drives MD + portfolio |
| 6 | `ORDER_REPLACED` | matching | order_id, new price/qty | cancel/replace |

## Design rules
- Fixed-size, trivially copyable records → zero-copy read on replay (`mmap` + cast).
- Little-endian on-wire; sequence `seq` is gap-free and monotonic.
- Versioned per schema; additive changes only (append fields, bump `version`).

> Seed a per-event note from `90-Templates/event-schema-template.md` as each
> lands. `NEW_ORDER` and `TRADE_EXECUTED` come first (Phase: persistence).
