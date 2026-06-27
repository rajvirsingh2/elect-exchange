// ======================================================================
//  libs/server/tests/order_entry_test.cpp
//  The capstone: WireRequest -> Engine -> WireResponse, first in-process
//  (handler over a real Engine), then over a real loopback TCP socket via
//  the EpollServer. A client places orders and a fill comes back.
// ======================================================================
#include "exchange/server/order_entry.hpp"

#include "exchange/engine/engine.hpp"
#include "exchange/gateway/epoll_server.hpp"
#include "exchange/gateway/protocol.hpp"

#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstring>
#include <thread>

namespace gw = exchange::gateway;
namespace srv = exchange::server;
namespace eng = exchange::engine;
using exchange::core::ClientId;
using exchange::core::Price;

using TestEngine = eng::Engine<1024, 4096>;

namespace {
gw::WireRequest newOrder(std::uint64_t id, std::uint64_t client, std::uint8_t side,
                         std::int64_t px, std::uint64_t qty) {
    gw::WireRequest r{};
    r.type = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
    r.version = 1; r.orderId = id; r.clientId = client;
    r.side = side; r.priceTicks = px; r.qty = qty;
    return r;
}

std::unique_ptr<TestEngine> makeEngine() {
    auto e = std::make_unique<TestEngine>(Price::fromTicks(10'000));
    e->registerAccount(ClientId{1}, exchange::risk::Limits{});
    e->registerAccount(ClientId{2}, exchange::risk::Limits{});
    return e;
}

int connectLoopback(std::uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons(port);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0) { ::close(fd); return -1; }
    return fd;
}
bool readFull(int fd, void* buf, std::size_t len) {
    auto* p = static_cast<std::byte*>(buf);
    for (std::size_t off = 0; off < len;) {
        const ssize_t g = ::read(fd, p + off, len - off);
        if (g <= 0) return false;
        off += static_cast<std::size_t>(g);
    }
    return true;
}
}  // namespace

// --- In-process: handler over a real Engine ---------------------------
TEST(OrderEntry, RestingOrderAcceptedAndBookUpdated) {
    auto e = makeEngine();
    srv::OrderEntryHandler<TestEngine> handler{*e};
    const auto resp = handler(newOrder(1, 1, /*buy*/ 0, 10'100, 10));
    EXPECT_EQ(resp.status, 0);
    EXPECT_EQ(resp.filledQty, 0u);
    EXPECT_EQ(resp.restingQty, 10u);
    EXPECT_EQ(e->marketData().bestBid(), Price::fromTicks(10'100));
}

TEST(OrderEntry, CrossingOrderReturnsFill) {
    auto e = makeEngine();
    srv::OrderEntryHandler<TestEngine> handler{*e};
    handler(newOrder(1, 1, /*sell*/ 1, 10'100, 10));        // resting ask
    const auto resp = handler(newOrder(2, 2, /*buy*/ 0, 10'100, 10));  // crosses
    EXPECT_EQ(resp.status, 0);
    EXPECT_EQ(resp.filledQty, 10u);
    EXPECT_EQ(resp.restingQty, 0u);
    EXPECT_EQ(e->marketData().totalVolume(), 10u);
}

TEST(OrderEntry, RiskRejectMapsToStatus) {
    auto e = std::make_unique<TestEngine>(Price::fromTicks(10'000));  // no accounts
    srv::OrderEntryHandler<TestEngine> handler{*e};
    const auto resp = handler(newOrder(1, 7, 0, 10'100, 10));  // unknown account
    EXPECT_EQ(resp.status, static_cast<std::uint16_t>(exchange::risk::Decision::UnknownAccount));
    EXPECT_TRUE(e->book().empty());
}

// --- Full stack over a real loopback socket ---------------------------
TEST(OrderEntry, EndToEndOverTcpProducesAFill) {
    auto engine = makeEngine();
    srv::OrderEntryHandler<TestEngine> handler{*engine};

    gw::EpollServer server;
    ASSERT_TRUE(server.start(0));
    const std::uint16_t port = server.port();

    std::atomic<bool> stop{false};
    std::thread loop([&] {
        // Engine is touched only on this thread.
        while (!stop.load(std::memory_order_relaxed)) server.pollOnce(10, handler);
    });

    const int cfd = connectLoopback(port);
    ASSERT_GE(cfd, 0);

    // 1) client1 rests an ask; 2) client2 buys through it.
    const gw::WireRequest ask = newOrder(1, 1, /*sell*/ 1, 10'100, 8);
    const gw::WireRequest buy = newOrder(2, 2, /*buy*/ 0, 10'150, 8);

    ASSERT_EQ(::write(cfd, &ask, sizeof(ask)), static_cast<ssize_t>(sizeof(ask)));
    gw::WireResponse r1{};
    ASSERT_TRUE(readFull(cfd, &r1, sizeof(r1)));
    EXPECT_EQ(r1.status, 0);
    EXPECT_EQ(r1.restingQty, 8u);     // ask rested

    ASSERT_EQ(::write(cfd, &buy, sizeof(buy)), static_cast<ssize_t>(sizeof(buy)));
    gw::WireResponse r2{};
    ASSERT_TRUE(readFull(cfd, &r2, sizeof(r2)));
    EXPECT_EQ(r2.status, 0);
    EXPECT_EQ(r2.orderId, 2u);
    EXPECT_EQ(r2.filledQty, 8u);      // fully filled over the wire

    stop.store(true);
    loop.join();
    ::close(cfd);
    server.close();

    // Engine state reflects the round trip (read after the loop thread joined).
    EXPECT_EQ(engine->marketData().totalVolume(), 8u);
    EXPECT_EQ(engine->risk().position(ClientId{2}), 8);
    EXPECT_EQ(engine->risk().position(ClientId{1}), -8);
}

TEST(OrderEntry, SnapshotReturnsDepthAndStats) {
    auto e = makeEngine();
    srv::OrderEntryHandler<TestEngine> handler{*e};
    handler(newOrder(1, 1, /*buy*/ 0, 10'010, 10));   // bid (best)
    handler(newOrder(2, 1, /*buy*/ 0, 10'000, 5));    // bid (lower, = floor)
    handler(newOrder(3, 2, /*sell*/ 1, 10'500, 8));   // ask 1.0500 x8

    const auto snap = handler.snapshot(7);
    EXPECT_EQ(snap.symbol, 7u);
    ASSERT_EQ(snap.numBids, 2u);
    EXPECT_EQ(snap.bids[0].priceTicks, 10'010);       // best bid first
    EXPECT_EQ(snap.bids[0].qty, 10u);
    EXPECT_EQ(snap.bids[1].priceTicks, 10'000);
    ASSERT_EQ(snap.numAsks, 1u);
    EXPECT_EQ(snap.asks[0].priceTicks, 10'500);
    EXPECT_EQ(snap.asks[0].qty, 8u);
}
