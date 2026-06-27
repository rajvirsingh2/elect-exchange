// ======================================================================
//  exchange/gateway/protocol.hpp
//  Fixed-size binary wire protocol. Each request/response is a single
//  trivially-copyable POD frame -> framing is just "have I got sizeof(T)
//  bytes yet?", and decode is a memcpy (zero-copy-friendly: a production
//  reader can reinterpret in place over an 8-aligned buffer).
//
//  Little-endian on the wire (host-native today; a canonical LE encode is
//  a documented follow-up for cross-arch clients).
// ======================================================================
#pragma once

#include "exchange/core/types.hpp"
#include "exchange/matching/types.hpp"

#include <cstdint>
#include <type_traits>

namespace exchange::gateway {

enum class MsgType : std::uint16_t {
    NewOrder = 1,
    Cancel   = 2,
    Query    = 3,   // one-shot depth snapshot for `symbol`
    Subscribe = 4,  // stream depth snapshots for `symbol`
    Status    = 5,  // request server stats
};

// 48-byte request frame (naturally 8-aligned, no padding holes we don't name).
struct WireRequest {
    std::uint16_t type;        // MsgType
    std::uint16_t version;
    std::uint32_t symbol;      // instrument id (routing key for sharding)
    std::uint64_t orderId;
    std::uint64_t clientId;
    std::uint8_t  side;        // 0 buy, 1 sell
    std::uint8_t  orderType;   // 0 limit
    std::uint8_t  timeInForce; // matching::TimeInForce: 0 GTC, 1 IOC, 2 FOK
    std::uint8_t  reserved1;
    std::uint32_t reserved2;
    std::int64_t  priceTicks;
    std::uint64_t qty;
};
static_assert(sizeof(WireRequest) == 48, "WireRequest must be 48 bytes");
static_assert(alignof(WireRequest) == 8);
static_assert(std::is_trivially_copyable_v<WireRequest>);

// 32-byte response frame.
struct WireResponse {
    std::uint16_t status;      // 0 = accepted; else a reject/decision code
    std::uint16_t reserved0;
    std::uint32_t reserved1;
    std::uint64_t orderId;
    std::uint64_t filledQty;
    std::uint64_t restingQty;
};
static_assert(sizeof(WireResponse) == 32, "WireResponse must be 32 bytes");
static_assert(alignof(WireResponse) == 8);
static_assert(std::is_trivially_copyable_v<WireResponse>);

// Depth snapshot reply (answer to a Query). Top-5 levels per side + stats.
inline constexpr std::size_t kDepth = 5;

struct DepthLevel {
    std::int64_t  priceTicks;
    std::uint64_t qty;
};
static_assert(sizeof(DepthLevel) == 16);

struct BookSnapshot {
    std::uint16_t kind;        // 1 = snapshot
    std::uint16_t numBids;     // levels populated (<= kDepth)
    std::uint16_t numAsks;
    std::uint16_t reserved0;
    std::uint32_t symbol;
    std::uint32_t reserved1;
    std::int64_t  lastTicks;
    std::uint64_t lastQty;
    std::uint64_t volume;
    double        vwap;
    DepthLevel    bids[kDepth];   // best-first (high -> low)
    DepthLevel    asks[kDepth];   // best-first (low -> high)
};
static_assert(sizeof(BookSnapshot) == 208);
static_assert(std::is_trivially_copyable_v<BookSnapshot>);

// Server stats reply (answer to a Status request). 56 bytes (distinct size).
struct StatusResponse {
    std::uint16_t kind;        // 3 = status
    std::uint16_t reserved0;
    std::uint32_t shards;
    std::uint64_t uptimeSec;
    std::uint64_t ordersReceived;
    std::uint64_t accepted;
    std::uint64_t rejected;
    std::uint64_t subscribers;
};
static_assert(sizeof(StatusResponse) == 48);
static_assert(std::is_trivially_copyable_v<StatusResponse>);

// Internal maker fill notice (matcher -> gateway, not sent to a socket): tells
// the gateway a resting order filled `qty` so it can release its credit.
struct FillNotice {
    std::uint16_t kind;        // 2 = fill notice
    std::uint16_t reserved0;
    std::uint32_t reserved1;
    std::uint64_t makerOrderId;
    std::uint64_t makerClient;
    std::uint64_t qty;
    std::int64_t  priceTicks;
};
static_assert(sizeof(FillNotice) == 40);
static_assert(std::is_trivially_copyable_v<FillNotice>);

// --- Translation to/from the matching domain --------------------------
[[nodiscard]] inline matching::NewOrder toNewOrder(const WireRequest& r) noexcept {
    return matching::NewOrder{
        core::OrderId{r.orderId},
        core::ClientId{r.clientId},
        r.side == 0 ? core::Side::Buy : core::Side::Sell,
        core::Price::fromTicks(r.priceTicks),
        core::Quantity{r.qty},
        static_cast<matching::TimeInForce>(r.timeInForce),
    };
}

[[nodiscard]] inline WireResponse makeResponse(std::uint16_t status, std::uint64_t orderId,
                                               std::uint64_t filled,
                                               std::uint64_t resting) noexcept {
    return WireResponse{status, 0, 0, orderId, filled, resting};
}

}  // namespace exchange::gateway
