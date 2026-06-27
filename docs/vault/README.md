---
title: Elect Exchange — Vault Home (MOC)
type: moc
tags: [moc, hft, exchange]
status: living
updated: 2026-06-21
---

# Elect Exchange — Engineering Vault

Map of Content for the whole build. This is an [Obsidian](https://obsidian.md)
vault: open this folder (`docs/vault`) as a vault. Suggested community plugins:
**Templater** (note scaffolding), **Dataview** (query benchmarks/ADRs),
**Mermaid** is built in.

## Folders

| Folder | Purpose |
|---|---|
| `00-Architecture` | System-wide diagrams, data/control flow, threading model. |
| `10-Components` | One note per component (gateway, risk, matching, …). |
| `20-Event-Schemas` | Binary/FlatBuffers layouts for every event + wire message. |
| `30-Benchmarks` | Dated latency/throughput runs. One note per benchmark campaign. |
| `40-ADRs` | Architecture Decision Records (immutable once accepted). |
| `90-Templates` | Templater templates for the note types above. |

## Tag taxonomy

Use tags, not just folders, so Dataview can slice across the vault.

- **Domain:** `#hft`, `#matching`, `#risk`, `#gateway`, `#marketdata`, `#persistence`, `#net`, `#concurrency`
- **Note type:** `#component`, `#adr`, `#benchmark`, `#schema`, `#diagram`, `#moc`
- **Status:** `#status/draft`, `#status/active`, `#status/accepted`, `#status/superseded`
- **Perf concern:** `#perf/latency`, `#perf/throughput`, `#perf/cache`, `#perf/lockfree`
- **Phase:** `#phase/0` … `#phase/6`

## Property (frontmatter) conventions

Every note carries YAML frontmatter so Dataview can index it. Core keys:
`title`, `type`, `tags`, `status`, `updated`, plus type-specific keys
(`component`, `p50_ns`, `p99_ns`, `decision`, …). See `90-Templates`.

## Dashboards (Dataview)

```dataview
TABLE status, updated FROM #component SORT file.name ASC
```

```dataview
TABLE p50_ns AS "p50 (ns)", p99_ns AS "p99 (ns)", commit FROM #benchmark SORT updated DESC
```

```dataview
TABLE decision, status FROM #adr SORT file.name ASC
```

## Start here

- [[System-Overview]] — component & data-flow diagram
- [[Order-Lifecycle-Sequence]] — LIMIT_BUY end-to-end sequence
- [[ADR-0001-fixed-point-price]] — first decision record
- [[Latency-Log]] — running benchmark history
