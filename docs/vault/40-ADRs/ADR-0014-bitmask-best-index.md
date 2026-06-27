---
title: "ADR-0014: Bitmask summary for O(1)-ish best-price advance"
type: adr
tags: [adr, status/accepted, matching, perf/latency, perf/cache]
status: accepted
decision: "Mirror per-level occupancy in a per-side bitmask; advance the best price via ctz/clz over words, not a linear level scan."
superseded_by: ""
date: 2026-06-21
updated: 2026-06-21
---

# ADR-0014: Bitmask summary for O(1)-ish best-price advance

## Context
ADR-0003 chose an array-of-levels book and flagged the one O(N) wart: when the
best price level empties, finding the next occupied level was a linear scan over
the price band. On a sparse book (levels far apart) that scan dominates the
match hot path.

## Decision
Mirror level occupancy in a per-side bitmask (`NumLevels/64` words). A level's
bit is set on its first resting order and cleared when it empties. Advancing the
best price after a depletion becomes a bit scan:
- best ask = lowest set bit  → `__builtin_ctzll` over words low→high
- best bid = highest set bit → `__builtin_clzll` over words high→low

Insert keeps its O(1) cached-best update (`max`/`min`) and just sets the bit;
only the empty-of-best path consults the mask. Cost drops from O(NumLevels) to
O(NumLevels/64) words — and each word check is one `tzcnt`/`lzcnt` instruction,
so the realistic cost is 1–2 words.

## Consequences
- Positive: best-advance is independent of how far apart price levels sit;
  predictable latency on sparse books; tiny memory (16 × u64 per side at
  NumLevels=1024). The level array stays the source of truth — the mask is a
  summary, kept in lock-step at the two existing mutation points.
- Negative / accepted: GCC/Clang builtins (`ctzll`/`clzll`); an MSVC port would
  use `_BitScanForward64`/`_BitScanReverse64`. A second summary tier
  (mask-of-masks) would push very large bands to O(1), unneeded at current sizes.

## Benchmarks / evidence
Correctness held: all 17 prior matching tests plus 2 new sparse-gap tests
(`OrderBookBestIndex`: bid/ask advance across ~500–4000-level gaps, reinsert,
multi-level sweep) — 19 matching tests green, 90 total. `BM_SparseBestAdvance`:
~1.27 µs in a Debug build to rest two bids 4000 levels apart, cancel the best
(forcing a cross-gap advance) and reset — where the old linear scan would walk
~4000 levels per advance. Release+native is far lower.
