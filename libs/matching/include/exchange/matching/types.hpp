// ======================================================================
//  exchange/matching/types.hpp
//  Matching-domain value types. Trivially copyable, ring/log friendly.
// ======================================================================
#pragma once

#include "exchange/core/types.hpp"

#include <cstdint>

namespace exchange::matching {

using core::ClientId;
using core::OrderId;
using core::Price;
using core::Quantity;
using core::Side;

// Time-in-force: how long an order may live before its remainder is killed.
//   GTC - good-till-cancel: rest any unfilled remainder (the default).
//   IOC - immediate-or-cancel: match what crosses now, drop the remainder.
//   FOK - fill-or-kill: only execute if the *entire* qty can fill at once,
//         otherwise reject with zero trades and no book change.
enum class TimeInForce : std::uint8_t {
    GTC = 0,
    IOC = 1,
    FOK = 2,
};

// Incoming order as seen by the book (already validated by the risk stage).
struct NewOrder {
    OrderId     id;
    ClientId    client;
    Side        side;
    Price       price;
    Quantity    qty;
    TimeInForce tif{TimeInForce::GTC};   // trailing default: old call sites unchanged
};

// One execution. By convention price = the resting (maker) order's price:
// the taker receives price improvement. taker is the incoming aggressor.
struct Trade {
    OrderId  makerId;
    OrderId  takerId;
    Price    price;
    Quantity qty;
    ClientId makerClient;   // resting party (appended -> positional reads stable)
    ClientId takerClient;   // incoming aggressor
};

// Self-trade prevention policy applied when a resting maker and the incoming
// taker carry the same ClientId (decided at the match point - exact + O(1)).
enum class SelfTradePolicy : std::uint8_t {
    None = 0,        // allow self-matching (STP disabled / handled upstream)
    CancelResting,   // drop the same-client resting maker, keep matching
    CancelAggressor, // stop and cancel the incoming order's remainder
};

enum class AddStatus : std::uint8_t {
    Accepted = 0,         // matched and/or rested
    RejectedPriceBand,    // price outside this book's [floor, floor+NumLevels)
    RejectedDuplicateId,  // id already resting in the book
    RejectedBookFull,     // order pool exhausted
    RejectedFillOrKill,   // FOK order could not fully fill -> zero trades
};

struct AddResult {
    AddStatus status{AddStatus::Accepted};
    Quantity  filled{};    // qty crossed against the opposite side
    Quantity  resting{};   // remainder posted to the book (0 if fully filled/IOC)
    bool      rested{false};

    [[nodiscard]] constexpr bool accepted() const noexcept {
        return status == AddStatus::Accepted;
    }
};

}  // namespace exchange::matching
