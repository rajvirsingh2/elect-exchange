// ======================================================================
//  exchange/risk/risk_engine.hpp
//  O(1) pre-trade risk gate. Sits inline in front of the matcher: every
//  order is checked here first, and a reject short-circuits before the
//  book is ever touched (protects book cache locality, sheds bad flow).
//
//  All checks are branch-light integer comparisons against per-account
//  state held in a flat hash map -> amortized O(1), no allocation on the
//  decision path. State (position, exposure, open-order count) is kept
//  current via lifecycle callbacks the sequencer invokes on accept/fill/
//  cancel. `check()` is const and never mutates -> safe to call hot.
// ======================================================================
#pragma once

#include "exchange/core/types.hpp"
#include "exchange/matching/types.hpp"   // NewOrder

#include <cstdint>
#include <limits>
#include <unordered_map>

namespace exchange::risk {

using core::ClientId;
using core::Price;
using core::Quantity;
using core::Side;
using matching::NewOrder;

enum class Decision : std::uint8_t {
    Accept = 0,
    InvalidQuantity,    // qty == 0
    InvalidPrice,       // non-positive / sentinel price
    OrderTooLarge,      // qty > maxOrderQty
    PositionLimit,      // projected net position breaches long/short cap
    CreditLimit,        // projected open notional breaches credit cap
    TooManyOpenOrders,  // open resting orders at the per-account cap
    UnknownAccount,     // no limits registered for this client
};

// Per-account caps. Defaults are permissive (effectively unlimited); a test
// or config sets only the dimension it wants to constrain.
struct Limits {
    Quantity      maxOrderQty{std::numeric_limits<std::uint64_t>::max()};
    std::int64_t  maxLong{std::numeric_limits<std::int64_t>::max()};   // max net long (qty)
    std::int64_t  maxShort{std::numeric_limits<std::int64_t>::max()};  // max net short magnitude
    std::int64_t  maxOpenNotionalTicks{std::numeric_limits<std::int64_t>::max()};
    std::uint32_t maxOpenOrders{std::numeric_limits<std::uint32_t>::max()};
};

class RiskEngine {
  public:
    void registerAccount(ClientId c, const Limits& l) {
        accounts_[key(c)] = Account{l, 0, 0, 0};
    }

    // Pure, O(1) pre-trade decision. Conservative: assumes the order could
    // fully fill (worst case for position) AND could rest (worst case for
    // open-order count / credit).
    [[nodiscard]] Decision check(const NewOrder& o) const noexcept {
        const auto it = accounts_.find(key(o.client));
        if (it == accounts_.end()) return Decision::UnknownAccount;
        const Account& a = it->second;

        if (o.qty.isZero()) return Decision::InvalidQuantity;
        if (!o.price.isValid() || o.price.ticks() <= 0) return Decision::InvalidPrice;

        const std::int64_t q = static_cast<std::int64_t>(o.qty.value());
        if (o.qty.value() > a.limits.maxOrderQty.value()) return Decision::OrderTooLarge;

        if (a.openOrders >= a.limits.maxOpenOrders) return Decision::TooManyOpenOrders;

        // Projected net position if this order fully fills.
        const std::int64_t projected =
            (o.side == Side::Buy) ? a.position + q : a.position - q;
        if (projected > a.limits.maxLong) return Decision::PositionLimit;
        if (projected < -a.limits.maxShort) return Decision::PositionLimit;

        // Credit: gross notional of resting exposure + this order.
        const std::int64_t add = o.price.ticks() * q;
        if (a.openNotional + add > a.limits.maxOpenNotionalTicks) {
            return Decision::CreditLimit;
        }
        return Decision::Accept;
    }

    // --- Lifecycle state maintenance -------------------------------------
    void onResting(ClientId c, Side s, Price p, Quantity q) noexcept {
        if (Account* a = find(c)) {
            ++a->openOrders;
            a->openNotional += p.ticks() * static_cast<std::int64_t>(q.value());
            (void)s;
        }
    }
    void onFill(ClientId c, Side s, Price p, Quantity q) noexcept {
        if (Account* a = find(c)) {
            const std::int64_t v = static_cast<std::int64_t>(q.value());
            a->position += (s == Side::Buy) ? v : -v;
            // A resting maker's exposure is released as it fills.
            a->openNotional -= p.ticks() * v;
            if (a->openNotional < 0) a->openNotional = 0;
        }
    }
    void onCancel(ClientId c, Side s, Price p, Quantity q) noexcept {
        if (Account* a = find(c)) {
            if (a->openOrders > 0) --a->openOrders;
            a->openNotional -= p.ticks() * static_cast<std::int64_t>(q.value());
            if (a->openNotional < 0) a->openNotional = 0;
            (void)s;
        }
    }

    // --- Observers --------------------------------------------------------
    [[nodiscard]] std::int64_t position(ClientId c) const noexcept {
        const auto it = accounts_.find(key(c));
        return it == accounts_.end() ? 0 : it->second.position;
    }
    [[nodiscard]] std::uint32_t openOrders(ClientId c) const noexcept {
        const auto it = accounts_.find(key(c));
        return it == accounts_.end() ? 0 : it->second.openOrders;
    }
    [[nodiscard]] std::int64_t openNotional(ClientId c) const noexcept {
        const auto it = accounts_.find(key(c));
        return it == accounts_.end() ? 0 : it->second.openNotional;
    }

  private:
    struct Account {
        Limits        limits{};
        std::int64_t  position{0};
        std::int64_t  openNotional{0};
        std::uint32_t openOrders{0};
    };

    static std::uint64_t key(ClientId c) noexcept {
        return static_cast<std::uint64_t>(c);
    }
    Account* find(ClientId c) noexcept {
        const auto it = accounts_.find(key(c));
        return it == accounts_.end() ? nullptr : &it->second;
    }

    std::unordered_map<std::uint64_t, Account> accounts_{};
};

}  // namespace exchange::risk
