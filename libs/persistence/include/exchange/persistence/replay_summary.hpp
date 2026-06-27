// ======================================================================
//  exchange/persistence/replay_summary.hpp
//  Fold an event log back into state — the event-sourcing payoff. Pure
//  read over the log; reconstructs per-client positions from scratch using
//  only the recorded NEW_ORDER (id -> client/side) and TRADE_EXECUTED
//  records. No engine, no book — proof the log alone is the source of truth.
// ======================================================================
#pragma once

#include "exchange/persistence/event_log.hpp"
#include "exchange/persistence/events.hpp"

#include <cstdint>
#include <map>
#include <span>
#include <unordered_map>

namespace exchange::persistence {

struct LogSummary {
    std::size_t   total{0};
    std::size_t   newOrders{0};
    std::size_t   trades{0};
    std::size_t   accepts{0};
    std::size_t   cancels{0};
    std::size_t   rejects{0};
    std::uint64_t tradedVolume{0};
    std::map<std::uint64_t, std::int64_t> position;   // clientId -> net signed qty
};

// side: 0 = buy (+qty), 1 = sell (-qty).
[[nodiscard]] inline std::int64_t signedQty(std::uint8_t side, std::uint64_t qty) noexcept {
    const auto q = static_cast<std::int64_t>(qty);
    return side == 0 ? q : -q;
}

[[nodiscard]] inline LogSummary summarize(const EventLog& log) {
    struct OrderInfo { std::uint64_t client; std::uint8_t side; };
    std::unordered_map<std::uint64_t, OrderInfo> orders;   // orderId -> who/side
    LogSummary s;

    log.replay([&](const EventHeader& h, std::span<const std::byte> pay) {
        ++s.total;
        switch (static_cast<EventType>(h.type)) {
            case EventType::NewOrder: {
                const auto p = EventLog::decode<NewOrderPayload>(pay);
                orders[p.orderId] = OrderInfo{p.clientId, p.side};
                ++s.newOrders;
                break;
            }
            case EventType::TradeExecuted: {
                const auto t = EventLog::decode<TradePayload>(pay);
                ++s.trades;
                s.tradedVolume += t.qty;
                if (const auto m = orders.find(t.makerId); m != orders.end()) {
                    s.position[m->second.client] += signedQty(m->second.side, t.qty);
                }
                if (const auto k = orders.find(t.takerId); k != orders.end()) {
                    s.position[k->second.client] += signedQty(k->second.side, t.qty);
                }
                break;
            }
            case EventType::OrderAccepted:  ++s.accepts; break;
            case EventType::OrderCancelled: ++s.cancels; break;
            case EventType::OrderRejected:  ++s.rejects; break;
        }
    });
    return s;
}

}  // namespace exchange::persistence
