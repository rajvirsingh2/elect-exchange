// ======================================================================
//  exchange/server/order_entry.hpp
//  Bridge between the wire protocol and the matching engine. Plug an
//  OrderEntryHandler into EpollServer::pollOnce and a client on a socket
//  can place orders that flow risk -> match -> log -> market data, with a
//  fill report returned over the wire.
//
//  Runs on the gateway/matching thread (single-threaded reactor): the
//  handler touches the Engine only from that thread, so no locking.
// ======================================================================
#pragma once

#include "exchange/core/types.hpp"
#include "exchange/gateway/protocol.hpp"
#include "exchange/marketdata/market_data.hpp"
#include "exchange/matching/types.hpp"
#include "exchange/risk/risk_engine.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace exchange::server {

namespace gw = gateway;

// Wire status codes returned in WireResponse.status. 0 = accepted.
enum class WireStatus : std::uint16_t {
    Accepted = 0,
    // 1..7 mirror risk::Decision (UnknownAccount, position/credit/etc.)
    RejectedPriceBand    = 20,
    RejectedDuplicateId  = 21,
    RejectedBookFull     = 22,
    RejectedFillOrKill   = 23,
    CancelFailed         = 30,
    UnknownMessage       = 40,
};

template <typename EngineT>
class OrderEntryHandler {
  public:
    explicit OrderEntryHandler(EngineT& engine) noexcept : engine_{engine} {}

    // Invoked per decoded frame by EpollServer; returns the reply frame.
    gw::WireResponse operator()(const gw::WireRequest& r) {
        const std::uint64_t ts = ++seq_;

        if (r.type == static_cast<std::uint16_t>(gw::MsgType::Cancel)) {
            const bool ok = engine_.cancel(
                core::OrderId{r.orderId}, core::ClientId{r.clientId},
                r.side == 0 ? core::Side::Buy : core::Side::Sell,
                core::Price::fromTicks(r.priceTicks), core::Quantity{r.qty}, ts);
            return gw::makeResponse(
                static_cast<std::uint16_t>(ok ? WireStatus::Accepted : WireStatus::CancelFailed),
                r.orderId, 0, 0);
        }

        if (r.type != static_cast<std::uint16_t>(gw::MsgType::NewOrder)) {
            return gw::makeResponse(static_cast<std::uint16_t>(WireStatus::UnknownMessage),
                                    r.orderId, 0, 0);
        }

        const auto res = engine_.submit(gw::toNewOrder(r), ts);
        return gw::makeResponse(mapStatus(res), r.orderId, res.book.filled.value(),
                                res.book.resting.value());
    }

    // Trades from the most recent order (for the worker's fill notices).
    [[nodiscard]] const std::vector<matching::Trade>& lastTrades() const {
        return engine_.lastTrades();
    }

        // Build a top-of-book depth snapshot for `symbol` from live market data.
    [[nodiscard]] gw::BookSnapshot snapshot(std::uint32_t symbol) {
        namespace md = marketdata;
        auto& m = engine_.marketData();
        gw::BookSnapshot s{};
        s.kind   = 1;
        s.symbol = symbol;

        std::array<md::MarketData::DepthLevel, gw::kDepth> buf{};
        const std::size_t nb = m.snapshot(core::Side::Buy, buf);
        s.numBids = static_cast<std::uint16_t>(nb);
        for (std::size_t i = 0; i < nb; ++i) {
            s.bids[i] = gw::DepthLevel{buf[i].price.ticks(), buf[i].qty.value()};
        }
        const std::size_t na = m.snapshot(core::Side::Sell, buf);
        s.numAsks = static_cast<std::uint16_t>(na);
        for (std::size_t i = 0; i < na; ++i) {
            s.asks[i] = gw::DepthLevel{buf[i].price.ticks(), buf[i].qty.value()};
        }
        const auto lt = m.lastTrade();
        s.lastTicks = lt.price.ticks();
        s.lastQty   = lt.qty.value();
        s.volume    = m.totalVolume();
        s.vwap      = m.vwap();
        return s;
    }

  private:
    static std::uint16_t mapStatus(const typename EngineT::SubmitResult& res) noexcept {
        if (res.risk != risk::Decision::Accept) {
            return static_cast<std::uint16_t>(res.risk);  // 1..7
        }
        switch (res.book.status) {
            case matching::AddStatus::Accepted:
                return static_cast<std::uint16_t>(WireStatus::Accepted);
            case matching::AddStatus::RejectedPriceBand:
                return static_cast<std::uint16_t>(WireStatus::RejectedPriceBand);
            case matching::AddStatus::RejectedDuplicateId:
                return static_cast<std::uint16_t>(WireStatus::RejectedDuplicateId);
            case matching::AddStatus::RejectedBookFull:
                return static_cast<std::uint16_t>(WireStatus::RejectedBookFull);
            case matching::AddStatus::RejectedFillOrKill:
                return static_cast<std::uint16_t>(WireStatus::RejectedFillOrKill);
        }
        return static_cast<std::uint16_t>(WireStatus::Accepted);
    }

    EngineT&      engine_;
    std::uint64_t seq_{0};
};

}  // namespace exchange::server
