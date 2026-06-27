// ======================================================================
//  exchange/core/types.hpp
//  Foundational, cache-friendly domain types shared across all modules.
//  Header-only, constexpr-first. No allocations, no virtuals.
// ======================================================================
#pragma once

#include <cstdint>
#include <compare>
#include <limits>

namespace exchange::core {

// --- Strong identifiers -----------------------------------------------
// 64-bit monotonic identifiers. Wrapped in enums-as-strong-typedefs so a
// clientId can never be silently used where an orderId is expected.
enum class OrderId   : std::uint64_t {};
enum class ClientId  : std::uint64_t {};
enum class SymbolId  : std::uint32_t {};   // interned symbol -> dense index

// --- Side / TIF / order type ------------------------------------------
enum class Side : std::uint8_t { Buy = 0, Sell = 1 };

enum class OrderType : std::uint8_t { Limit = 0, Market = 1 };

enum class TimeInForce : std::uint8_t { Day = 0, IOC = 1, FOK = 2, GTC = 3 };

[[nodiscard]] constexpr Side opposite(Side s) noexcept {
    return s == Side::Buy ? Side::Sell : Side::Buy;
}

// --- Fixed-point price -------------------------------------------------
// Floating point is banned on the matching hot path: rounding is
// non-deterministic across compilers and breaks exact price-level keys.
// Price is an integral number of ticks. With kScale = 1e4, a tick of
// 0.0001 covers FX/equity venues; adjust per-venue at compile time.
//
// Trivially copyable, 8 bytes, totally ordered -> usable as an array index
// key and as the comparison key for price-time priority.
class Price {
  public:
    using rep = std::int64_t;
    static constexpr rep kScale = 10'000;   // ticks per whole unit

    constexpr Price() noexcept = default;
    explicit constexpr Price(rep ticks) noexcept : ticks_{ticks} {}

    [[nodiscard]] static constexpr Price fromTicks(rep ticks) noexcept {
        return Price{ticks};
    }
    [[nodiscard]] static constexpr Price fromDouble(double units) noexcept {
        // Round-to-nearest; only used off the hot path (ingest/config).
        return Price{static_cast<rep>(units * static_cast<double>(kScale) +
                                      (units >= 0 ? 0.5 : -0.5))};
    }

    [[nodiscard]] constexpr rep    ticks()  const noexcept { return ticks_; }
    [[nodiscard]] constexpr double toDouble() const noexcept {
        return static_cast<double>(ticks_) / static_cast<double>(kScale);
    }

    [[nodiscard]] static constexpr Price invalid() noexcept {
        return Price{std::numeric_limits<rep>::min()};
    }
    [[nodiscard]] constexpr bool isValid() const noexcept {
        return ticks_ != std::numeric_limits<rep>::min();
    }

    // Defaulted three-way comparison: enables <, <=, ==, ... in one line
    // and gives the matching engine an exact price-priority key.
    [[nodiscard]] constexpr auto operator<=>(const Price&) const = default;

  private:
    rep ticks_{0};
};

// --- Quantity ----------------------------------------------------------
// Integral shares/lots/contracts. Kept distinct from Price to prevent
// accidental price*qty mixing without an explicit notional() helper.
class Quantity {
  public:
    using rep = std::uint64_t;

    constexpr Quantity() noexcept = default;
    explicit constexpr Quantity(rep q) noexcept : qty_{q} {}

    [[nodiscard]] constexpr rep  value() const noexcept { return qty_; }
    [[nodiscard]] constexpr bool isZero() const noexcept { return qty_ == 0; }

    constexpr Quantity& operator-=(Quantity o) noexcept { qty_ -= o.qty_; return *this; }
    constexpr Quantity& operator+=(Quantity o) noexcept { qty_ += o.qty_; return *this; }

    [[nodiscard]] constexpr auto operator<=>(const Quantity&) const = default;

  private:
    rep qty_{0};
};

[[nodiscard]] constexpr Quantity operator-(Quantity a, Quantity b) noexcept {
    return Quantity{a.value() - b.value()};
}
[[nodiscard]] constexpr Quantity operator+(Quantity a, Quantity b) noexcept {
    return Quantity{a.value() + b.value()};
}

// Cache-line constant for alignment of hot, concurrently-accessed structs.
inline constexpr std::size_t kCacheLine = 64;

}  // namespace exchange::core
