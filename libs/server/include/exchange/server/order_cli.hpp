// ======================================================================
//  exchange/server/order_cli.hpp
//  Text <-> wire helpers for the order-entry CLI. Pure (no sockets) so the
//  parser/formatter are unit-tested; the client binary just does I/O.
//
//  Command grammar (whitespace separated):
//    new    <symbol> <buy|sell> <price> <qty> [clientId] [orderId] [gtc|ioc|fok]
//    cancel <orderId> <symbol> <buy|sell> <price> <qty> [clientId]
//  `price` is a decimal (e.g. 1.0150); converted to int64 ticks (scale 1e4).
// ======================================================================
#pragma once

#include "exchange/core/types.hpp"
#include "exchange/gateway/protocol.hpp"

#include <cstdint>
#include <cstddef>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace exchange::server {

namespace gw = gateway;

struct ParseResult {
    bool            ok{false};
    bool            isQuery{false};   // reply is a depth snapshot
    bool            isStatus{false};  // reply is a StatusResponse
    std::string     error;
    gw::WireRequest req{};
};

namespace detail {
inline std::vector<std::string> tokens(std::string_view line) {
    std::vector<std::string> out;
    std::istringstream       is{std::string(line)};
    std::string              t;
    while (is >> t) out.push_back(t);
    return out;
}
inline bool parseSide(const std::string& s, std::uint8_t& side) {
    if (s == "buy" || s == "b" || s == "0") { side = 0; return true; }
    if (s == "sell" || s == "s" || s == "1") { side = 1; return true; }
    return false;
}
inline bool parseTif(const std::string& s, std::uint8_t& tif) {
    if (s == "gtc" || s == "GTC") { tif = 0; return true; }
    if (s == "ioc" || s == "IOC") { tif = 1; return true; }
    if (s == "fok" || s == "FOK") { tif = 2; return true; }
    return false;
}
}  // namespace detail

// Deterministic pseudo-random in-band order for load testing. `rng` is an
// xorshift64 state advanced in place. Prices land in [1, 16383] ticks (the
// demo server's band), qty in [1, 50], side alternating-ish via the low bit.
[[nodiscard]] inline gw::WireRequest randomOrder(std::uint64_t id, std::uint32_t symbol,
                                                 std::uint64_t client, std::uint64_t& rng) {
    rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;   // xorshift64
    gw::WireRequest r{};
    r.type       = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
    r.version    = 1;
    r.symbol     = symbol;
    r.orderId    = id;
    r.clientId   = client;
    r.side       = static_cast<std::uint8_t>(rng & 1u);
    r.priceTicks = static_cast<std::int64_t>(1 + (rng >> 8) % 16383);
    r.qty        = 1 + (rng >> 24) % 50;
    return r;
}

// Parse one command line. `autoId` is used as the order id when the command
// omits it (the caller supplies a monotonic counter).
[[nodiscard]] inline ParseResult parseCommand(std::string_view line, std::uint64_t autoId) {
    const auto tok = detail::tokens(line);
    ParseResult r;
    gw::WireRequest& q = r.req;
    q.version = 1;

    try {
        if (!tok.empty() && tok[0] == "new") {
            if (tok.size() < 5) { r.error = "usage: new <symbol> <buy|sell> <price> <qty> [client] [id] [gtc|ioc|fok]"; return r; }
            q.type    = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
            q.symbol  = static_cast<std::uint32_t>(std::stoul(tok[1]));
            if (!detail::parseSide(tok[2], q.side)) { r.error = "side must be buy/sell"; return r; }
            q.priceTicks = core::Price::fromDouble(std::stod(tok[3])).ticks();
            q.qty        = std::stoull(tok[4]);
            // Optional trailing tokens: [client] [id] and/or a time-in-force
            // keyword (gtc|ioc|fok), in any order. Numbers fill client then id.
            q.timeInForce = 0;   // GTC default
            std::uint64_t nums[2]{1, autoId};
            int ni = 0;
            for (std::size_t i = 5; i < tok.size(); ++i) {
                std::uint8_t t{};
                if (detail::parseTif(tok[i], t)) { q.timeInForce = t; continue; }
                if (ni < 2) { nums[ni++] = std::stoull(tok[i]); }
            }
            q.clientId = nums[0];
            q.orderId  = nums[1];
            r.ok = true;
            return r;
        }
        if (!tok.empty() && tok[0] == "cancel") {
            if (tok.size() < 6) { r.error = "usage: cancel <id> <symbol> <buy|sell> <price> <qty> [client]"; return r; }
            q.type     = static_cast<std::uint16_t>(gw::MsgType::Cancel);
            q.orderId  = std::stoull(tok[1]);
            q.symbol   = static_cast<std::uint32_t>(std::stoul(tok[2]));
            if (!detail::parseSide(tok[3], q.side)) { r.error = "side must be buy/sell"; return r; }
            q.priceTicks = core::Price::fromDouble(std::stod(tok[4])).ticks();
            q.qty        = std::stoull(tok[5]);
            q.clientId   = tok.size() > 6 ? std::stoull(tok[6]) : 1;
            r.ok = true;
            return r;
        }
        if (!tok.empty() && tok[0] == "status") {
            q.type     = static_cast<std::uint16_t>(gw::MsgType::Status);
            r.ok       = true;
            r.isStatus = true;
            return r;
        }
                if (!tok.empty() && (tok[0] == "book" || tok[0] == "md")) {
            if (tok.size() < 2) { r.error = "usage: book <symbol>"; return r; }
            q.type    = static_cast<std::uint16_t>(gw::MsgType::Query);
            q.symbol  = static_cast<std::uint32_t>(std::stoul(tok[1]));
            r.ok      = true;
            r.isQuery = true;
            return r;
        }
                r.error = tok.empty() ? "empty" : ("unknown command: " + tok[0]);
    } catch (const std::exception&) {
        r.error = "bad number in command";
    }
    return r;
}

// Map a status code to text (mirrors server::WireStatus / risk::Decision).
[[nodiscard]] inline std::string statusText(std::uint16_t s) {
    switch (s) {
        case 0:  return "ACCEPTED";
        case 1:  return "REJECT:invalid-qty";
        case 2:  return "REJECT:invalid-price";
        case 3:  return "REJECT:order-too-large";
        case 4:  return "REJECT:position-limit";
        case 5:  return "REJECT:credit-limit";
        case 6:  return "REJECT:too-many-open-orders";
        case 7:  return "REJECT:unknown-account";
        case 20: return "REJECT:price-out-of-band";
        case 21: return "REJECT:duplicate-id";
        case 22: return "REJECT:book-full";
        case 30: return "REJECT:cancel-failed";
        case 40: return "REJECT:unknown-message";
        default: return "REJECT:code-" + std::to_string(s);
    }
}

[[nodiscard]] inline std::string formatResponse(const gw::WireResponse& resp) {
    std::ostringstream os;
    os << "id=" << resp.orderId << "  " << statusText(resp.status)
       << "  filled=" << resp.filledQty << "  resting=" << resp.restingQty;
    return os.str();
}


// Render a depth snapshot as a price ladder (asks high->low, then bids).
[[nodiscard]] inline std::string formatSnapshot(const gw::BookSnapshot& s) {
    std::ostringstream os;
    os << "  symbol " << s.symbol << "  (vol " << s.volume
       << "  vwap " << s.vwap << ")\n";
    for (std::size_t i = s.numAsks; i-- > 0;) {
        os << "    ASK " << core::Price::fromTicks(s.asks[i].priceTicks).toDouble()
           << " x " << s.asks[i].qty << "\n";
    }
    os << "    ----\n";
    for (std::uint16_t i = 0; i < s.numBids; ++i) {
        os << "    BID " << core::Price::fromTicks(s.bids[i].priceTicks).toDouble()
           << " x " << s.bids[i].qty << "\n";
    }
    if (s.lastQty > 0) {
        os << "    last " << core::Price::fromTicks(s.lastTicks).toDouble()
           << " x " << s.lastQty;
    } else {
        os << "    (no trades yet)";
    }
    return os.str();
}


[[nodiscard]] inline std::string formatStatus(const gw::StatusResponse& s) {
    std::ostringstream os;
    os << "server: up " << s.uptimeSec << "s, " << s.shards << " shards\n"
       << "  orders received : " << s.ordersReceived << "\n"
       << "  accepted        : " << s.accepted << "\n"
       << "  rejected        : " << s.rejected << "\n"
       << "  subscribers     : " << s.subscribers;
    return os.str();
}

}  // namespace exchange::server
