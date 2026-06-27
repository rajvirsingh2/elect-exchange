// ======================================================================
//  exchange/persistence/events.hpp
//  Wire/log event schemas. Every record on the append-only log is a fixed
//  24-byte EventHeader followed by a fixed-size, trivially-copyable payload.
//  Layout is stable and little-endian-on-disk; additive versioning only.
// ======================================================================
#pragma once

#include <cstdint>
#include <type_traits>

namespace exchange::persistence {

// Stable numeric discriminators — never reuse, never renumber (see Events.md).
enum class EventType : std::uint16_t {
    NewOrder      = 1,
    OrderAccepted = 2,
    OrderRejected = 3,
    OrderCancelled = 4,
    TradeExecuted = 5,
};

// Fixed 24-byte header. Field order chosen so the struct is naturally
// 8-aligned with no padding -> sizeof == 24 on every ABI we target.
struct EventHeader {
    std::uint16_t type;       // EventType discriminator
    std::uint16_t version;    // schema version for `type`
    std::uint32_t len;        // total record bytes incl. this header
    std::uint64_t seq;        // monotonic, gap-free sequence number
    std::uint64_t ts_ns;      // event time (TSC-derived nanoseconds)
};
static_assert(sizeof(EventHeader) == 24, "EventHeader must be exactly 24 bytes");
static_assert(alignof(EventHeader) == 8);
static_assert(std::is_trivially_copyable_v<EventHeader>);

// --- Payloads (header precedes each in the byte stream) ----------------
struct NewOrderPayload {
    std::uint64_t orderId;
    std::uint64_t clientId;
    std::uint32_t symbol;
    std::uint8_t  side;        // 0 = buy, 1 = sell
    std::uint8_t  orderType;   // 0 = limit, 1 = market
    std::uint16_t reserved;    // pad to 8-byte alignment; keep zero
    std::int64_t  priceTicks;
    std::uint64_t qty;
};
static_assert(sizeof(NewOrderPayload) == 40);
static_assert(std::is_trivially_copyable_v<NewOrderPayload>);

struct TradePayload {
    std::uint64_t makerId;
    std::uint64_t takerId;
    std::int64_t  priceTicks;
    std::uint64_t qty;
};
static_assert(sizeof(TradePayload) == 32);
static_assert(std::is_trivially_copyable_v<TradePayload>);

struct AckPayload {        // ORDER_ACCEPTED: remainder rested
    std::uint64_t orderId;
    std::uint64_t restingQty;
};
static_assert(sizeof(AckPayload) == 16);
static_assert(std::is_trivially_copyable_v<AckPayload>);

struct RejectPayload {     // ORDER_REJECTED: risk/validation reason
    std::uint64_t orderId;
    std::uint16_t reason;  // maps to risk::Decision
    std::uint16_t reserved0;
    std::uint32_t reserved1;
};
static_assert(sizeof(RejectPayload) == 16);
static_assert(std::is_trivially_copyable_v<RejectPayload>);

struct CancelPayload {
    std::uint64_t orderId;
    std::uint64_t remainingQty;
};
static_assert(sizeof(CancelPayload) == 16);
static_assert(std::is_trivially_copyable_v<CancelPayload>);

}  // namespace exchange::persistence
