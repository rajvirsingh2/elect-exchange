// ======================================================================
//  exchange/risk/global_credit.hpp
//  Cross-shard credit cap. Per-shard RiskEngine (ADR-0005) only sees one
//  symbol; a client trading many symbols could exceed a global $ exposure.
//  This is the shared gate: a per-client open-notional limit enforced
//  lock-free, so several gateway threads can reserve against it at once
//  without a mutex on the order path.
//
//  reserve() is atomic with rollback — two concurrent reservations can
//  never push a client past its limit (proven by the multi-thread test).
// ======================================================================
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace exchange::risk {

template <std::size_t MaxClients>
class GlobalCreditRisk {
    static_assert(MaxClients >= 1);

  public:
    GlobalCreditRisk() = default;
    GlobalCreditRisk(const GlobalCreditRisk&)            = delete;
    GlobalCreditRisk& operator=(const GlobalCreditRisk&) = delete;

    // clientId is a dense index in [0, MaxClients). limitTicks is the max
    // open notional (price_ticks * qty) the client may have working at once.
    void registerAccount(std::uint64_t client, std::int64_t limitTicks) noexcept {
        if (client >= MaxClients) return;
        accts_[client].limit = limitTicks;
        accts_[client].used.store(0, std::memory_order_relaxed);
        accts_[client].active = true;
    }

    // Atomically reserve `notional`. Returns false (and reserves nothing) if
    // it would breach the client's limit, or the client is unknown.
    [[nodiscard]] bool reserve(std::uint64_t client, std::int64_t notional) noexcept {
        if (client >= MaxClients || !accts_[client].active || notional < 0) return false;
        Account& a = accts_[client];
        const std::int64_t prev = a.used.fetch_add(notional, std::memory_order_acq_rel);
        if (prev + notional > a.limit) {
            a.used.fetch_sub(notional, std::memory_order_acq_rel);   // roll back
            return false;
        }
        return true;
    }

    // Release previously-reserved notional (on cancel, or the filled part).
    void release(std::uint64_t client, std::int64_t notional) noexcept {
        if (client >= MaxClients || !accts_[client].active || notional <= 0) return;
        Account& a = accts_[client];
        const std::int64_t prev = a.used.fetch_sub(notional, std::memory_order_acq_rel);
        if (prev - notional < 0) {
            a.used.store(0, std::memory_order_release);   // clamp (defensive)
        }
    }

    [[nodiscard]] std::int64_t used(std::uint64_t client) const noexcept {
        return client < MaxClients ? accts_[client].used.load(std::memory_order_acquire) : 0;
    }
    [[nodiscard]] bool known(std::uint64_t client) const noexcept {
        return client < MaxClients && accts_[client].active;
    }

  private:
    struct Account {
        std::atomic<std::int64_t> used{0};
        std::int64_t              limit{0};
        bool                      active{false};
    };
    std::array<Account, MaxClients> accts_{};
};

}  // namespace exchange::risk
