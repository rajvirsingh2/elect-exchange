---
title: "<% tp.file.title %>"
type: component
component: <gateway|risk|matching|marketdata|persistence|core>
tags: [component, status/draft, phase/0]
status: draft
owner: Rajvir
latency_budget_ns: 0      # share of the end-to-end budget this stage may spend
updated: <% tp.date.now("YYYY-MM-DD") %>
depends_on: []            # [[other-component]] links
---

# <% tp.file.title %>

## Responsibility
One sentence. What this component owns, and what it explicitly does NOT.

## Public interface
```cpp
// API surface — types in, types out. Keep it small and trivially copyable.
```

## Data structures & memory layout
- Hot struct(s), size in bytes, alignment, why.
- Cache-line ownership / false-sharing avoidance.
- Allocation strategy (arena / pool / none on hot path).

## Concurrency model
- Threads that touch this, ownership boundaries.
- Synchronization: lock-free? `std::memory_order` used? SPSC/MPMC queue?

## Invariants
- [ ] Invariant 1
- [ ] Invariant 2

## Test plan (write first)
- [ ] Happy path
- [ ] Boundary / overflow
- [ ] Invalid-state rejection
- [ ] Concurrency / ordering (where relevant)

## Latency budget
Target p50 / p99 for this stage: __ / __ ns. Links to [[Latency-Log]] runs.

## Open questions
-

## Links
- ADRs: 
- Schemas: 
- Diagram: 
