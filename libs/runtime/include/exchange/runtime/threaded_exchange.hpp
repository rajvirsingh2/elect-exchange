// ======================================================================
//  exchange/runtime/threaded_exchange.hpp
//  Full production assembly (ADR-0011): three roles across two threads
//  plus clients.
//
//    gateway thread :  epoll decode -> inbound ring (conn = fd);
//                      drain reply ring -> writeTo(conn)
//    matching thread:  MatchingWorker drains inbound -> engine -> reply ring
//                      (pinned to an isolated core)
//
//  The two rings are each strictly single-producer/single-consumer:
//    inbound  : produced by gateway thread, consumed by matching thread
//    replies  : produced by matching thread, consumed by gateway thread
//  so the wait-free SpscRing applies and nothing locks. The connection id
//  carried on every message routes the reply back to the right socket.
// ======================================================================
#pragma once

#include "exchange/gateway/epoll_server.hpp"
#include "exchange/gateway/protocol.hpp"
#include "exchange/runtime/affinity.hpp"
#include "exchange/runtime/matching_worker.hpp"

#include <atomic>
#include <cstdint>

namespace exchange::runtime {

template <typename EngineT, std::size_t RingCapacity>
class ThreadedExchange {
  public:
    explicit ThreadedExchange(core::Price floorPrice) : worker_{floorPrice} {}

    [[nodiscard]] EngineT&          engine() noexcept { return worker_.engine(); }
    [[nodiscard]] std::uint16_t     port() const noexcept { return server_.port(); }

    bool start(std::uint16_t port) { return server_.start(port); }
    void close() { server_.close(); }

    // --- Matching thread entrypoint ---------------------------------------
    void runMatching(std::atomic<bool>& stop, int pinCore = -1) {
        worker_.runUntilStopped(stop, pinCore);
    }

    // --- Gateway thread: one iteration ------------------------------------
    // Decode inbound frames straight into the inbound ring (tagged with the
    // connection fd), then flush any matcher replies back to their sockets.
    void gatewayPollOnce(int timeoutMs) {
        server_.pollOnceFramed(timeoutMs, [&](int fd, const gw::WireRequest& req) {
            const Inbound msg{static_cast<std::uint64_t>(fd), req};
            while (!worker_.inbound().push(msg)) {
                cpuRelax();   // matcher catching up
            }
        });
        Outbound reply;
        while (worker_.replies().pop(reply)) {
            // Internal frames (maker fill notices, MD broadcasts) are not for
            // this single-connection assembly; drop them.
            if (reply.len == sizeof(gw::FillNotice)) continue;
            if (reply.conn == kBroadcastConn) continue;
            server_.writeTo(static_cast<int>(reply.conn), reply.bytes.data(), reply.len);
        }
    }

    // Convenience loop for the gateway thread.
    void runGateway(std::atomic<bool>& stop, int timeoutMs = 5) {
        while (!stop.load(std::memory_order_relaxed)) {
            gatewayPollOnce(timeoutMs);
        }
        gatewayPollOnce(0);   // final drain of replies
    }

  private:
    MatchingWorker<EngineT, RingCapacity> worker_;
    gw::EpollServer                       server_;
};

}  // namespace exchange::runtime
