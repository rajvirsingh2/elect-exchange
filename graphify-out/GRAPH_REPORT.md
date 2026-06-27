# Graph Report - .  (2026-06-21)

## Corpus Check
- cluster-only mode — file stats not available

## Summary
- 828 nodes · 1115 edges · 47 communities (34 shown, 13 thin omitted)
- Extraction: 99% EXTRACTED · 1% INFERRED · 0% AMBIGUOUS · INFERRED: 15 edges (avg confidence: 0.83)
- Token cost: 0 input · 0 output

## Community Hubs (Navigation)
- [[_COMMUNITY_Order Book Implementation|Order Book Implementation]]
- [[_COMMUNITY_Byte Stream Framing|Byte Stream Framing]]
- [[_COMMUNITY_Order Processing Benchmarks|Order Processing Benchmarks]]
- [[_COMMUNITY_Market Data Structures|Market Data Structures]]
- [[_COMMUNITY_Event Payload Definitions|Event Payload Definitions]]
- [[_COMMUNITY_Matching Logic Tests|Matching Logic Tests]]
- [[_COMMUNITY_Architecture and Design Records|Architecture and Design Records]]
- [[_COMMUNITY_Core Execution Engine|Core Execution Engine]]
- [[_COMMUNITY_Risk Management Logic|Risk Management Logic]]
- [[_COMMUNITY_Risk Limit Validation|Risk Limit Validation]]
- [[_COMMUNITY_Epoll Network Server|Epoll Network Server]]
- [[_COMMUNITY_Wire Protocol Definition|Wire Protocol Definition]]
- [[_COMMUNITY_Order Status Types|Order Status Types]]
- [[_COMMUNITY_Event Logging System|Event Logging System]]
- [[_COMMUNITY_Price and Numeric Types|Price and Numeric Types]]
- [[_COMMUNITY_Persistence Layer Tests|Persistence Layer Tests]]
- [[_COMMUNITY_Market Data Tests|Market Data Tests]]
- [[_COMMUNITY_End-to-End Order Entry|End-to-End Order Entry]]
- [[_COMMUNITY_SPSC Ring Buffer|SPSC Ring Buffer]]
- [[_COMMUNITY_Thread Affinity and Workers|Thread Affinity and Workers]]
- [[_COMMUNITY_Network Server Tests|Network Server Tests]]
- [[_COMMUNITY_Integration Testing|Integration Testing]]
- [[_COMMUNITY_Type System Unit Tests|Type System Unit Tests]]
- [[_COMMUNITY_Frame Assembly Logic|Frame Assembly Logic]]
- [[_COMMUNITY_Matching Performance Benchmarks|Matching Performance Benchmarks]]
- [[_COMMUNITY_System Component Overview|System Component Overview]]
- [[_COMMUNITY_Graphing Utilities|Graphing Utilities]]
- [[_COMMUNITY_Project Root Build|Project Root Build]]
- [[_COMMUNITY_Gateway Library|Gateway Library]]
- [[_COMMUNITY_Threading Runtime|Threading Runtime]]
- [[_COMMUNITY_Server Bridge|Server Bridge]]
- [[_COMMUNITY_Application Configuration|Application Configuration]]
- [[_COMMUNITY_Project Documentation|Project Documentation]]
- [[_COMMUNITY_Engineering Knowledge Base|Engineering Knowledge Base]]
- [[_COMMUNITY_Community 34|Community 34]]
- [[_COMMUNITY_Community 35|Community 35]]
- [[_COMMUNITY_Community 36|Community 36]]
- [[_COMMUNITY_Community 37|Community 37]]
- [[_COMMUNITY_Community 38|Community 38]]
- [[_COMMUNITY_Community 39|Community 39]]
- [[_COMMUNITY_Community 40|Community 40]]
- [[_COMMUNITY_Community 41|Community 41]]
- [[_COMMUNITY_Community 42|Community 42]]
- [[_COMMUNITY_Community 43|Community 43]]
- [[_COMMUNITY_Community 45|Community 45]]
- [[_COMMUNITY_Community 46|Community 46]]

## God Nodes (most connected - your core abstractions)
1. `OrderBook` - 53 edges
2. `TEST()` - 28 edges
3. `MarketData` - 26 edges
4. `Engine` - 20 edges
5. `EpollServer` - 20 edges
6. `WireRequest` - 20 edges
7. `SpscRing` - 17 edges
8. `FlatHashIndex` - 17 edges
9. `RiskEngine` - 16 edges
10. `EventLog` - 15 edges

## Surprising Connections (you probably didn't know these)
- `ADR-0001: Fixed-point Price` --implements--> `Exchange Core Library`  [INFERRED]
  docs/vault/40-ADRs/ADR-0001-fixed-point-price.md → libs/core/CMakeLists.txt
- `drainLevel()` --calls--> `Sink`  [INFERRED]
  libs/matching/include/exchange/matching/order_book.hpp → libs/gateway/include/exchange/gateway/frame.hpp
- `Exchange Server App` --references--> `Engine Orchestrator Library`  [EXTRACTED]
  apps/exchange_server/CMakeLists.txt → libs/engine/CMakeLists.txt
- `Elect Exchange Root Build` --calls--> `Exchange Core Library`  [EXTRACTED]
  CMakeLists.txt → libs/core/CMakeLists.txt
- `TEST()` --calls--> `Handler`  [INFERRED]
  libs/server/tests/order_entry_test.cpp → libs/gateway/include/exchange/gateway/epoll_server.hpp

## Import Cycles
- None detected.

## Communities (47 total, 13 thin omitted)

### Community 0 - "Order Book Implementation"
Cohesion: 0.06
Nodes (45): AddResult, Index, Level, array, ClientId, int64_t, MaxOrders, NewOrder (+37 more)

### Community 1 - "Byte Stream Framing"
Cohesion: 0.05
Nodes (42): int64_t, NewOrder, Side, uint64_t, BM_WorkerSubmitThroughRing(), buy(), State, uint64_t (+34 more)

### Community 2 - "Order Processing Benchmarks"
Cohesion: 0.06
Nodes (38): AdvancesAcrossSparseGaps, AggressiveBuyFullyCrossesRestingAsk, AskAdvancesAcrossSparseGapsAndReinserts, Book, BuyExecutesAtRestingMakerPriceNotTakerLimit, CancelAggressorKeepsMakerDropsIncoming, CancelRemovesAndRecomputesBest, CancelRestingDropsOwnMakerNoTrade (+30 more)

### Community 3 - "Market Data Structures"
Cohesion: 0.06
Nodes (37): ADR-0002: SPSC Ring Design, ADR-0003: Orderbook Array of Levels, ADR-0007: Engine Orchestration, ADR-0010: Threading Model, ADR-0017: First optimized measurement pass, BM_MpmcRoundTrip(), BM_PriceCompare(), BM_QuantityDecrement() (+29 more)

### Community 4 - "Event Payload Definitions"
Cohesion: 0.08
Nodes (23): DepthLevel, __int128, int64_t, Price, Quantity, Side, size_t, span (+15 more)

### Community 5 - "Matching Logic Tests"
Cohesion: 0.07
Nodes (30): EmitsMultipleFramesInOneFeed, EmitsOneCompleteFrame, FrameSizesAreStable, HandlesByteAtATimeDelivery, LeavesTrailingPartialBuffered, byte, FrameAssembler, int64_t (+22 more)

### Community 6 - "Architecture and Design Records"
Cohesion: 0.06
Nodes (33): EraseMidChainKeepsOthersFindable, FlatHashIndex, InsertFindErase, int64_t, uint64_t, uint8_t, WireRequest, int64_t (+25 more)

### Community 7 - "Core Execution Engine"
Cohesion: 0.07
Nodes (36): int64_t, uint16_t, uint32_t, uint64_t, uint8_t, AckPayload, orderId, restingQty (+28 more)

### Community 8 - "Risk Management Logic"
Cohesion: 0.07
Nodes (26): Engine, book_, log_, md_, risk_, touched_, ClientId, EventLog (+18 more)

### Community 9 - "Risk Limit Validation"
Cohesion: 0.08
Nodes (19): Cell, MpmcRing, cells_, dequeuePos_, enqueuePos_, kMask, emplace(), SpscRing (+11 more)

### Community 10 - "Epoll Network Server"
Cohesion: 0.15
Nodes (19): Account, Decision, ClientId, int64_t, NewOrder, Price, Quantity, Side (+11 more)

### Community 11 - "Wire Protocol Definition"
Cohesion: 0.07
Nodes (25): AcceptsWithinAllLimits, EnforcesCreditNotionalLimit, EnforcesLongPositionLimit, EnforcesOpenOrderRateLimit, EnforcesShortPositionLimit, FillReleasesRestingExposure, int64_t, NewOrder (+17 more)

### Community 12 - "Order Status Types"
Cohesion: 0.09
Nodes (29): makeResponse(), toNewOrder(), WireRequest, clientId, orderId, orderType, priceTicks, qty (+21 more)

### Community 13 - "Event Logging System"
Cohesion: 0.11
Nodes (18): EpollServer, conns_, epfd_, kBacklog, kMaxEvents, listenFd_, pollLoop(), pollOnce() (+10 more)

### Community 14 - "Price and Numeric Types"
Cohesion: 0.09
Nodes (24): AddStatus, ClientId, OrderId, Price, Quantity, Side, AddResult, filled (+16 more)

### Community 15 - "Persistence Layer Tests"
Cohesion: 0.12
Nodes (16): byte, EventType, path, size_t, span, uint16_t, uint64_t, vector (+8 more)

### Community 16 - "Market Data Tests"
Cohesion: 0.13
Nodes (8): operator-(), opposite(), Price, kScale, Quantity, qty_, Side, rep

### Community 17 - "End-to-End Order Entry"
Cohesion: 0.11
Nodes (19): AppendAssignsMonotonicGapFreeSeq, BytesSizeMatchesRecordLayout, DecodeRoundTripsPayload, FileRoundTripIsByteIdentical, EventLog, int64_t, NewOrderPayload, path (+11 more)

### Community 18 - "SPSC Ring Buffer"
Cohesion: 0.14
Nodes (19): array, BestTracksNewBetterLevels, BookDelta, EmptyHasNoTopOfBook, L1FromDeltas, L2DepthSnapshotIsBestFirst, LevelUpdateOverwritesQty, int64_t (+11 more)

### Community 19 - "Thread Affinity and Workers"
Cohesion: 0.16
Nodes (11): Bucket, Capacity, FlatHashIndex, buckets_, kMask, kNil, nextPow2AtLeast(), array (+3 more)

### Community 20 - "Network Server Tests"
Cohesion: 0.12
Nodes (19): CrossingOrderReturnsFill, EndToEndOverTcpProducesAFill, Handler, int64_t, size_t, TestEngine, uint16_t, uint64_t (+11 more)

### Community 21 - "Integration Testing"
Cohesion: 0.13
Nodes (11): Affinity, atomic, EngineT, EpollServer, MatchingWorker, Price, uint16_t, RingCapacity (+3 more)

### Community 22 - "Type System Unit Tests"
Cohesion: 0.15
Nodes (16): EpollServer, int64_t, size_t, uint16_t, uint64_t, uint8_t, WireRequest, WireResponse (+8 more)

### Community 23 - "Frame Assembly Logic"
Cohesion: 0.16
Nodes (10): EngineT, atomic, Price, OrderEntryHandler, OutRing, MpmcMatchingWorker, engine_, handler_ (+2 more)

### Community 24 - "Matching Performance Benchmarks"
Cohesion: 0.17
Nodes (10): InRing, EngineT, Price, cpuRelax(), pinCurrentThread(), MatchingWorker, engine_, handler_ (+2 more)

### Community 25 - "System Component Overview"
Cohesion: 0.20
Nodes (13): ClientOverTcpDrivesPinnedMatcher, int64_t, size_t, uint16_t, uint64_t, uint8_t, WireRequest, connectLoopback() (+5 more)

### Community 26 - "Graphing Utilities"
Cohesion: 0.18
Nodes (10): ArithmeticAndZeroDetection, DefaultIsZeroAndValid, FreeOperators, FromDoubleRoundsToNearestTick, InvalidSentinelIsDistinguishable, Side, OppositeIsInvolution, Price (+2 more)

### Community 27 - "Project Root Build"
Cohesion: 0.24
Nodes (8): feed(), FrameAssembler, buf_, byte, size_t, span, vector, Sink

### Community 28 - "Gateway Library"
Cohesion: 0.20
Nodes (10): atomic, uint64_t, WireRequest, WireResponse, Inbound, conn, req, Outbound (+2 more)

### Community 29 - "Threading Runtime"
Cohesion: 0.32
Nodes (6): BM_RestAskThenCross(), BM_RestThenCancel(), BM_SparseBestAdvance(), State, Trade, NullSink

### Community 30 - "Server Bridge"
Cohesion: 0.33
Nodes (6): Exchange Server App, Engine Orchestrator Library, Market Data Library, Matching Engine Library, Persistence Library, Risk Engine Library

### Community 31 - "Application Configuration"
Cohesion: 0.67
Nodes (3): ADR-0009: Gateway↔Engine wiring via a handler bridge, ADR-0011: Three-thread assembly (gateway ⇄ matcher over SPSC), Server (Gateway↔Engine bridge)

### Community 32 - "Project Documentation"
Cohesion: 0.67
Nodes (3): ADR-0012: Bounded MPMC ring for multi-gateway ingress, ADR-0013: MPMC ingress integration (many gateways, one matcher), MPMC Ring (ingress aggregator)

## Knowledge Gaps
- **401 isolated node(s):** `Side`, `kScale`, `qty_`, `Price`, `DefaultIsZeroAndValid` (+396 more)
  These have ≤1 connection - possible missing edges or undocumented components.
- **13 thin communities (<3 nodes) omitted from report** — run `graphify query` to explore isolated nodes.

## Suggested Questions
_Questions this graph is uniquely positioned to answer:_

- **Why does `Protocol` connect `Matching Logic Tests` to `Wire Protocol Definition`, `Event Logging System`, `Network Server Tests`, `Integration Testing`, `Type System Unit Tests`, `Gateway Library`?**
  _High betweenness centrality (0.291) - this node is a cross-community bridge._
- **Why does `Engine` connect `Byte Stream Framing` to `Architecture and Design Records`, `Network Server Tests`, `Frame Assembly Logic`, `System Component Overview`, `Gateway Library`?**
  _High betweenness centrality (0.188) - this node is a cross-community bridge._
- **Why does `array` connect `SPSC Ring Buffer` to `Order Book Implementation`, `Event Logging System`?**
  _High betweenness centrality (0.150) - this node is a cross-community bridge._
- **What connects `Side`, `kScale`, `qty_` to the rest of the system?**
  _415 weakly-connected nodes found - possible documentation gaps or missing edges._
- **Should `Order Book Implementation` be split into smaller, more focused modules?**
  _Cohesion score 0.06331976481230213 - nodes in this community are weakly interconnected._
- **Should `Byte Stream Framing` be split into smaller, more focused modules?**
  _Cohesion score 0.050241545893719805 - nodes in this community are weakly interconnected._
- **Should `Order Processing Benchmarks` be split into smaller, more focused modules?**
  _Cohesion score 0.06153846153846154 - nodes in this community are weakly interconnected._