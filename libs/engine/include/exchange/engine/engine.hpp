// ======================================================================
//  exchange/engine/engine.hpp
//  Orchestrator that wires the pipeline for one symbol shard:
//    risk gate -> order book (match + STP) -> event log + market data.
//
//  This is the single-threaded "matching core" that, in production, runs
//  pinned to one isolated core. Inputs arrive from the gateway via an
//  SpscRing; outputs (event log records, MD deltas/ticks) would themselves
//  be pushed onto downstream SpscRings. Here the downstream sinks are owned
//  inline so the whole path is unit-testable end to end.
//
//  Order of effects per accepted order (matches the lifecycle sequence):
//    1. NEW_ORDER appended to the log.
//    2. For each execution: TRADE_EXECUTED logged, MD trade tick, and both
//       parties' positions updated in risk.
//    3. Touched opposite-side levels -> MD book deltas (final qty).
//    4. Resting remainder: ORDER_ACCEPTED logged, risk.onResting, MD delta.
// ======================================================================
#pragma once

#include "exchange/core/types.hpp"
#include "exchange/marketdata/market_data.hpp"
#include "exchange/matching/order_book.hpp"
#include "exchange/matching/types.hpp"
#include "exchange/persistence/event_log.hpp"
#include "exchange/persistence/events.hpp"
#include "exchange/risk/risk_engine.hpp"

#include <cstdint>
#include <vector>

namespace exchange::engine {

namespace md = marketdata;
namespace mt = matching;
namespace ps = persistence;

using core::ClientId;
using core::OrderId;
using core::Price;
using core::Quantity;
using core::Side;
using mt::NewOrder;

template <std::size_t NumLevels, std::size_t MaxOrders>
class Engine {
  public:
    struct SubmitResult {
        risk::Decision  risk{risk::Decision::Accept};
        mt::AddResult   book{};
        [[nodiscard]] bool accepted() const noexcept {
            return risk == risk::Decision::Accept;
        }
    };

    explicit Engine(Price floorPrice) : book_{floorPrice} {}

    void registerAccount(ClientId c, const risk::Limits& l) { risk_.registerAccount(c, l); }
    void setSelfTradePolicy(mt::SelfTradePolicy p) noexcept { book_.setSelfTradePolicy(p); }

    SubmitResult submit(const NewOrder& o, std::uint64_t ts_ns) {
        // 1. Pre-trade risk gate — reject short-circuits before the book.
        const risk::Decision d = risk_.check(o);
        if (d != risk::Decision::Accept) {
            log_.append(ps::EventType::OrderRejected, 1, ts_ns,
                        ps::RejectPayload{static_cast<std::uint64_t>(o.id),
                                          static_cast<std::uint16_t>(d), 0, 0});
            return {d, {}};
        }

        // 2. Record intake.
        log_.append(ps::EventType::NewOrder, 1, ts_ns, toNewOrderPayload(o));

        // 3. Match. The sink fans each execution out to log + MD + risk, and
        //    records the trades so callers (e.g. credit accounting) can react.
        touched_.clear();
        trades_.clear();
        auto sink = [&](const mt::Trade& t) {
            log_.append(ps::EventType::TradeExecuted, 1, ts_ns,
                        ps::TradePayload{static_cast<std::uint64_t>(t.makerId),
                                         static_cast<std::uint64_t>(t.takerId),
                                         t.price.ticks(), t.qty.value()});
            md_.onTrade(md::TradeTick{t.price, t.qty});
            // Position attribution: taker on its side, maker on the opposite.
            risk_.onFill(t.takerClient, o.side, t.price, t.qty);
            risk_.onFill(t.makerClient, core::opposite(o.side), t.price, t.qty);
            touched_.push_back(t.price.ticks());
            trades_.push_back(t);
        };
        const mt::AddResult res = book_.addLimit(o, sink);

        // 4. Publish opposite-side level changes (final quantities post-match).
        const Side opp = core::opposite(o.side);
        for (const std::int64_t px : touched_) {
            const Price p = Price::fromTicks(px);
            md_.onBookDelta(md::BookDelta{opp, p, book_.qtyAt(opp, p)});
        }

        // 5. Resting remainder.
        if (res.rested) {
            log_.append(ps::EventType::OrderAccepted, 1, ts_ns,
                        ps::AckPayload{static_cast<std::uint64_t>(o.id), res.resting.value()});
            risk_.onResting(o.client, o.side, o.price, res.resting);
            md_.onBookDelta(md::BookDelta{o.side, o.price, book_.qtyAt(o.side, o.price)});
        }
        return {d, res};
    }

    // Cancel a resting order. Caller supplies the order's coordinates (the
    // gateway/session tracks them); a production engine would keep its own
    // resting-order table to avoid this.
    bool cancel(OrderId id, ClientId c, Side s, Price p, Quantity remaining,
                std::uint64_t ts_ns) {
        if (!book_.cancel(id)) return false;
        log_.append(ps::EventType::OrderCancelled, 1, ts_ns,
                    ps::CancelPayload{static_cast<std::uint64_t>(id), remaining.value()});
        risk_.onCancel(c, s, p, remaining);
        md_.onBookDelta(md::BookDelta{s, p, book_.qtyAt(s, p)});
        return true;
    }

    // --- Accessors (inspection / wiring) ----------------------------------
    [[nodiscard]] ps::EventLog&                 log() noexcept { return log_; }
    [[nodiscard]] md::MarketData&               marketData() noexcept { return md_; }
    [[nodiscard]] risk::RiskEngine&             risk() noexcept { return risk_; }
    [[nodiscard]] mt::OrderBook<NumLevels, MaxOrders>& book() noexcept { return book_; }
    // Trades produced by the most recent submit() (for credit/exec feedback).
    [[nodiscard]] const std::vector<mt::Trade>& lastTrades() const noexcept { return trades_; }

  private:
    static ps::NewOrderPayload toNewOrderPayload(const NewOrder& o) noexcept {
        return ps::NewOrderPayload{static_cast<std::uint64_t>(o.id),
                                   static_cast<std::uint64_t>(o.client),
                                   /*symbol=*/0,
                                   static_cast<std::uint8_t>(o.side),
                                   /*orderType=limit*/ 0, 0,
                                   o.price.ticks(), o.qty.value()};
    }

    mt::OrderBook<NumLevels, MaxOrders> book_;
    risk::RiskEngine                    risk_{};
    ps::EventLog                        log_{};
    md::MarketData                      md_{};
    std::vector<std::int64_t>           touched_{};  // scratch: prices touched per submit
    std::vector<mt::Trade>              trades_{};   // trades from the last submit()
};

}  // namespace exchange::engine
