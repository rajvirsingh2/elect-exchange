// ======================================================================
//  exchange/runtime/matching_worker.hpp
//  The pinned matching thread. Replaces the inline gateway->engine call
//  (ADR-0009) with the production seam (ADR-0010): a single matching
//  thread that drains an inbound ring, runs the engine, and publishes onto
//  a reply ring. The gateway thread is the other end of both rings.
//
//  The ring type is a template parameter so the SAME worker serves both
//  topologies (no code duplication):
//    * SpscRing  (default) — one gateway thread  -> one matcher (ADR-0010)
//    * MpmcRing            — many gateway threads -> one matcher (ADR-0013)
//  Use the `MpmcMatchingWorker` alias below for the fan-in case.
//
//  Messages carry a connection id so the gateway can route the reply back
//  to the originating socket.
// ======================================================================
#pragma once

#include "exchange/core/mpmc_ring.hpp"
#include "exchange/core/spsc_ring.hpp"
#include "exchange/engine/engine.hpp"
#include "exchange/gateway/protocol.hpp"
#include "exchange/runtime/affinity.hpp"
#include "exchange/server/order_entry.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace exchange::runtime {

namespace gw = gateway;

// conn sentinel marking a market-data broadcast (fan to subscribers, not one fd).
inline constexpr std::uint64_t kBroadcastConn = ~std::uint64_t{0};

// Ring payloads: trivially copyable so they live in a ring directly.
struct Inbound {
    std::uint64_t   conn;   // originating connection id (routing key)
    gw::WireRequest req;
};
// A reply can be a 32-byte order ack (WireResponse) or a 208-byte depth
// snapshot (BookSnapshot); carry it as a sized byte buffer so one ring serves
// both. Trivially copyable -> fits an SpscRing/MpmcRing directly.
inline constexpr std::size_t kMaxReply = 256;

struct Outbound {
    std::uint64_t              conn{};
    std::uint16_t              len{};
    std::array<std::byte, kMaxReply> bytes{};

    template <typename T>
    void set(const T& v) noexcept {
        static_assert(sizeof(T) <= kMaxReply);
        std::memcpy(bytes.data(), &v, sizeof(T));
        len = static_cast<std::uint16_t>(sizeof(T));
    }
    [[nodiscard]] gw::WireResponse response() const noexcept {
        gw::WireResponse r{};
        std::memcpy(&r, bytes.data(), sizeof(r));
        return r;
    }
};

template <typename EngineT, std::size_t RingCapacity,
          template <typename, std::size_t> class Ring = core::SpscRing>
class MatchingWorker {
  public:
    using InRing  = Ring<Inbound, RingCapacity>;
    using OutRing = Ring<Outbound, RingCapacity>;

    explicit MatchingWorker(core::Price floorPrice)
        : engine_{floorPrice}, handler_{engine_} {}

    [[nodiscard]] EngineT& engine() noexcept { return engine_; }
    // Turn on per-order market-data broadcasts (called when a subscriber joins).
    void enableBroadcast() noexcept { broadcast_.store(true, std::memory_order_release); }
    [[nodiscard]] InRing&  inbound() noexcept { return in_; }
    [[nodiscard]] OutRing& replies() noexcept { return out_; }

    // Process at most one inbound message. Returns false if the inbound ring
    // was empty. Used directly in single-threaded tests/benchmarks.
    bool step() {
        Inbound msg;
        if (!in_.pop(msg)) return false;
        Outbound reply;
        reply.conn = msg.conn;
        if (msg.req.type == static_cast<std::uint16_t>(gw::MsgType::Query)) {
            reply.set(handler_.snapshot(msg.req.symbol));   // depth + stats
            pushReply(reply);
            return true;
        }

        const gw::WireResponse ack = handler_(msg.req);     // order/cancel ack
        reply.set(ack);
        pushReply(reply);

        if (msg.req.type == static_cast<std::uint16_t>(gw::MsgType::NewOrder)) {
            // Fill notice per trade -> gateway releases the maker's credit.
            for (const auto& t : handler_.lastTrades()) {
                Outbound note;
                note.conn = msg.conn;
                note.set(gw::FillNotice{2, 0, 0,
                                        static_cast<std::uint64_t>(t.makerId),
                                        static_cast<std::uint64_t>(t.makerClient),
                                        t.qty.value(), t.price.ticks()});
                pushReply(note);
            }
            // Book changed -> broadcast a fresh snapshot, but only if someone
            // is actually subscribed (avoids building snapshots on the hot path).
            if (ack.status == 0 && broadcast_.load(std::memory_order_acquire)) {
                Outbound bcast;
                bcast.conn = kBroadcastConn;
                bcast.set(handler_.snapshot(msg.req.symbol));
                pushReply(bcast);
            }
        }
        return true;
    }

    // Run the matching loop until `stop` is set. Optionally pins to `pinCore`.
    void pushReply(const Outbound& o) {
        while (!out_.push(o)) {
            cpuRelax();   // reply ring full: gateway is draining; spin briefly
        }
    }

        void runUntilStopped(std::atomic<bool>& stop, int pinCore = -1) {
        (void)pinCurrentThread(pinCore);   // best-effort; proceeds unpinned on failure
        while (!stop.load(std::memory_order_relaxed)) {
            if (!step()) {
                cpuRelax();   // inbound idle
            }
        }
        while (step()) {}   // drain anything that arrived just before the stop
    }

  private:
    EngineT                            engine_;
    server::OrderEntryHandler<EngineT> handler_;
    InRing                             in_{};
    OutRing                            out_{};
    std::atomic<bool>                  broadcast_{false};   // any subscribers?
};

// Multi-producer ingress variant: N gateway threads -> one matcher (ADR-0013).
template <typename EngineT, std::size_t RingCapacity>
using MpmcMatchingWorker = MatchingWorker<EngineT, RingCapacity, core::MpmcRing>;

}  // namespace exchange::runtime
