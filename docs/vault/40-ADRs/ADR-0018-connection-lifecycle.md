---
id: ADR-0018
title: "Connection lifecycle — write-result reporting and drop notifications"
status: accepted
date: 2026-06-22
decision: "writeTo() returns real success; the poll loop reports dropped fds via an onClose callback so the app can purge subscriber sets and never fan data to a recycled fd."
tags: [gateway, networking, market-data, robustness]
---

# ADR-0018 — Connection lifecycle: write-result reporting & drop notifications

## Context

The gateway streams L2 depth snapshots to a set of subscriber fds
([[ADR-0008-epoll-gateway]] / the live market-data push). Two latent bugs lived
in the original `EpollServer`:

1. **`writeTo()` was fire-and-forget.** `writeAll` looped on `::write` but
   discarded the result, and `writeTo` always returned `true`. A caller could
   never tell that a peer had hung up (EPIPE / ECONNRESET).

2. **The application's subscriber set was never purged.** When a watcher
   disconnected, the read side eventually saw EOF and `dropClient` closed the fd
   inside the server — but the `subscribers` map in `apps/exchange_gateway`
   still held that fd. Every later broadcast wrote to a closed fd, and worse,
   once the OS **recycled that fd number** for a new (unrelated) connection, the
   stale entry would fan market data to the wrong client.

This is a correctness/security wart, not a throughput one: stale fds leak market
data across connections.

## Decision

Two small, composable changes — no new types, no allocation on the hot path:

- **`writeAll` / `writeTo` return `bool`.** `true` iff every byte was written.
  Transient conditions (`EAGAIN`/`EWOULDBLOCK`/`EINTR`) are retried; a hard
  error (`EPIPE`/`ECONNRESET`/closed fd) returns `false`. Callers may use the
  result to drop a dead fd.

- **`pollOnceFramed` gains an optional `onClose(fd)` callback.** A second
  overload threads `onClose` through `pollLoop → serviceClient → dropClient`;
  it fires after the server has closed and erased the fd, on both peer EOF and
  hard read errors. The original 2-argument overload is preserved (it forwards a
  no-op), so `ThreadedExchange` and existing callers are untouched.

The sharded gateway app now:
- purges the closed fd from **every** subscriber vector in its `onClose` handler;
- prunes a subscriber inline during fan-out when `writeTo` returns `false`
  (`std::remove_if` over the symbol's fd vector). Belt and suspenders: a peer
  that dies between polls is dropped on the next broadcast attempt.

## Consequences

- **Correct:** market data can never be sent to a stale or recycled fd. A
  disconnecting watcher is forgotten within one poll cycle.
- **Cheap:** the common path (write succeeds) is a single `bool` return; pruning
  only touches the vector when a write actually fails.
- **Backward compatible:** the no-arg-onClose overload keeps the runtime
  assembly and tests compiling unchanged.
- **Still single-threaded ownership:** the subscriber map is mutated only on the
  gateway thread (poll + drain), so no locking is introduced.

## Verification

- New loopback unit test `EpollServer.ReportsClosedConnectionsAndFailedWrites`:
  connect → frame seen on fd N → `writeTo(N)` true → peer `close()` → `onClose`
  fires for N → `writeTo(N)` now false.
- `apps/exchange_gateway`, `libs/runtime/threaded_exchange.hpp`, and the gateway
  test all compile clean under `-std=c++2b`.

See [[ADR-0008-epoll-gateway]] and the live-market-data push notes.
