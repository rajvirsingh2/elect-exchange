// ======================================================================
//  exchange/marketdata/market_data.hpp
//  Market-data aggregator. Maintains a book *view* from deltas emitted by
//  the matcher (so it runs on its own consumer thread, fed by an SpscRing,
//  entirely off the matching hot path — see ADR-0006). Produces:
//    * L1  — top of book (best bid/ask + sizes)
//    * L2  — depth snapshot, best-first
//    * VWAP + traded volume + last trade
//
//  Inputs are intentionally minimal and decoupled from the book's internals:
//  the matcher reports each touched level's *new total* quantity.
// ======================================================================
#pragma once

#include "exchange/core/types.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>

namespace exchange::marketdata {

using core::Price;
using core::Quantity;
using core::Side;

// One price level's resting total changed. newQty == 0 removes the level.
struct BookDelta {
    Side     side;
    Price    price;
    Quantity newQty;   // total resting quantity now at `price` (0 = gone)
};

struct TradeTick {
    Price    price;
    Quantity qty;
};

class MarketData {
  public:
    struct DepthLevel {
        Price    price;
        Quantity qty;
    };

    // --- Ingest (from the matcher's MD ring) ------------------------------
    void onBookDelta(const BookDelta& d) {
        auto& book = (d.side == Side::Buy) ? bids_ : asks_;
        if (d.newQty.isZero()) {
            book.erase(d.price.ticks());
        } else {
            book[d.price.ticks()] = d.newQty.value();
        }
    }

    void onTrade(const TradeTick& t) {
        last_         = t;
        haveLast_     = true;
        volume_      += t.qty.value();
        sumTickQty_  += static_cast<__int128>(t.price.ticks()) *
                        static_cast<__int128>(t.qty.value());
    }

    // --- L1 (top of book) -------------------------------------------------
    [[nodiscard]] Price bestBid() const noexcept {
        return bids_.empty() ? Price::invalid() : Price::fromTicks(bids_.rbegin()->first);
    }
    [[nodiscard]] Quantity bestBidQty() const noexcept {
        return bids_.empty() ? Quantity{0} : Quantity{bids_.rbegin()->second};
    }
    [[nodiscard]] Price bestAsk() const noexcept {
        return asks_.empty() ? Price::invalid() : Price::fromTicks(asks_.begin()->first);
    }
    [[nodiscard]] Quantity bestAskQty() const noexcept {
        return asks_.empty() ? Quantity{0} : Quantity{asks_.begin()->second};
    }

    // --- L2 (depth) -------------------------------------------------------
    // Fill `out` with up to out.size() levels, best-first (bids high->low,
    // asks low->high). Returns the number of levels written.
    [[nodiscard]] std::size_t snapshot(Side s, std::span<DepthLevel> out) const {
        std::size_t n = 0;
        if (s == Side::Buy) {
            for (auto it = bids_.rbegin(); it != bids_.rend() && n < out.size(); ++it, ++n) {
                out[n] = {Price::fromTicks(it->first), Quantity{it->second}};
            }
        } else {
            for (auto it = asks_.begin(); it != asks_.end() && n < out.size(); ++it, ++n) {
                out[n] = {Price::fromTicks(it->first), Quantity{it->second}};
            }
        }
        return n;
    }

    [[nodiscard]] std::size_t bidLevels() const noexcept { return bids_.size(); }
    [[nodiscard]] std::size_t askLevels() const noexcept { return asks_.size(); }

    // --- Trade statistics -------------------------------------------------
    [[nodiscard]] std::uint64_t totalVolume() const noexcept { return volume_; }
    [[nodiscard]] bool          haveLastTrade() const noexcept { return haveLast_; }
    [[nodiscard]] TradeTick     lastTrade() const noexcept { return last_; }

    // Session VWAP in tick units: sum(price*qty)/sum(qty). 0 if no volume.
    [[nodiscard]] double vwapTicks() const noexcept {
        if (volume_ == 0) return 0.0;
        return static_cast<double>(sumTickQty_) / static_cast<double>(volume_);
    }
    // VWAP in price units.
    [[nodiscard]] double vwap() const noexcept {
        return vwapTicks() / static_cast<double>(Price::kScale);
    }

  private:
    // Ordered by price ticks -> best is an end of the map; ordered iteration
    // gives top-N depth directly. (Off the hot path; array+cached-best is the
    // documented optimization if MD ever becomes a bottleneck.)
    std::map<std::int64_t, std::uint64_t> bids_{};
    std::map<std::int64_t, std::uint64_t> asks_{};

    TradeTick     last_{};
    bool          haveLast_{false};
    std::uint64_t volume_{0};
    __int128      sumTickQty_{0};
};

}  // namespace exchange::marketdata
