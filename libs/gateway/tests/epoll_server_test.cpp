// ======================================================================
//  libs/gateway/tests/epoll_server_test.cpp
//  Loopback integration: real epoll server on an ephemeral port, a client
//  socket sends framed orders, the server's handler replies. Exercises the
//  full accept -> read -> assemble -> respond path over TCP.
// ======================================================================
#include "exchange/gateway/epoll_server.hpp"
#include "exchange/gateway/protocol.hpp"

#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>

namespace gw = exchange::gateway;

namespace {
// Accept handler: echo back as filled in full.
gw::WireResponse acceptHandler(const gw::WireRequest& r) {
    return gw::makeResponse(/*status=*/0, r.orderId, /*filled=*/r.qty, /*resting=*/0);
}

int connectLoopback(std::uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port        = htons(port);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool readFull(int fd, void* buf, std::size_t len) {
    auto* p = static_cast<std::byte*>(buf);
    std::size_t off = 0;
    while (off < len) {
        const ssize_t g = ::read(fd, p + off, len - off);
        if (g <= 0) return false;
        off += static_cast<std::size_t>(g);
    }
    return true;
}

gw::WireRequest mkReq(std::uint64_t id, std::uint8_t side, std::int64_t px, std::uint64_t qty) {
    gw::WireRequest r{};
    r.type = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
    r.version = 1; r.orderId = id; r.clientId = 1;
    r.side = side; r.priceTicks = px; r.qty = qty;
    return r;
}
}  // namespace

TEST(EpollServer, StartsOnEphemeralPort) {
    gw::EpollServer s;
    ASSERT_TRUE(s.start(0));
    EXPECT_GT(s.port(), 0);
    EXPECT_TRUE(s.running());
}

TEST(EpollServer, RoundTripsAnOrderOverLoopback) {
    gw::EpollServer server;
    ASSERT_TRUE(server.start(0));
    const std::uint16_t port = server.port();

    std::atomic<bool> stop{false};
    std::thread loop([&] {
        while (!stop.load(std::memory_order_relaxed)) {
            server.pollOnce(10, acceptHandler);
        }
    });

    const int cfd = connectLoopback(port);
    ASSERT_GE(cfd, 0);

    const gw::WireRequest req = mkReq(123, /*buy*/ 0, 10000, 25);
    ASSERT_EQ(::write(cfd, &req, sizeof(req)), static_cast<ssize_t>(sizeof(req)));

    gw::WireResponse resp{};
    ASSERT_TRUE(readFull(cfd, &resp, sizeof(resp)));
    EXPECT_EQ(resp.status, 0);
    EXPECT_EQ(resp.orderId, 123u);
    EXPECT_EQ(resp.filledQty, 25u);

    stop.store(true);
    loop.join();
    ::close(cfd);
    server.close();
}

TEST(EpollServer, ReassemblesAFrameSplitAcrossTwoWrites) {
    gw::EpollServer server;
    ASSERT_TRUE(server.start(0));
    const std::uint16_t port = server.port();

    std::atomic<bool> stop{false};
    std::thread loop([&] {
        while (!stop.load(std::memory_order_relaxed)) server.pollOnce(10, acceptHandler);
    });

    const int cfd = connectLoopback(port);
    ASSERT_GE(cfd, 0);

    const gw::WireRequest req = mkReq(456, 1, 20000, 9);
    const auto* p = reinterpret_cast<const std::byte*>(&req);
    // Send the frame in two pieces with a gap; the server must buffer.
    ASSERT_EQ(::write(cfd, p, 20), 20);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    ASSERT_EQ(::write(cfd, p + 20, sizeof(req) - 20),
              static_cast<ssize_t>(sizeof(req) - 20));

    gw::WireResponse resp{};
    ASSERT_TRUE(readFull(cfd, &resp, sizeof(resp)));
    EXPECT_EQ(resp.orderId, 456u);
    EXPECT_EQ(resp.filledQty, 9u);

    stop.store(true);
    loop.join();
    ::close(cfd);
    server.close();
}

// A peer that hangs up must be reported via the onClose callback, and writeTo
// to that fd must then report failure (so callers can purge subscriber sets).
TEST(EpollServer, ReportsClosedConnectionsAndFailedWrites) {
    gw::EpollServer server;
    ASSERT_TRUE(server.start(0));
    const std::uint16_t port = server.port();

    const int cfd = connectLoopback(port);
    ASSERT_GE(cfd, 0);
    const gw::WireRequest req = mkReq(/*id=*/77, /*side=*/0, /*px=*/10000, /*qty=*/3);
    ASSERT_EQ(::write(cfd, &req, sizeof(req)), static_cast<ssize_t>(sizeof(req)));

    int seenFd = -1, closedFd = -1;
    for (int i = 0; i < 50 && seenFd < 0; ++i) {
        server.pollOnceFramed(20,
            [&](int fd, const gw::WireRequest&) { seenFd = fd; },
            [&](int fd) { closedFd = fd; });
    }
    ASSERT_GE(seenFd, 0);

    // Still connected: writeTo succeeds.
    const gw::WireResponse resp = gw::makeResponse(0, 77, 3, 0);
    EXPECT_TRUE(server.writeTo(seenFd, &resp, sizeof(resp)));

    // Peer disconnects -> onClose must fire for that fd.
    ::close(cfd);
    for (int i = 0; i < 50 && closedFd != seenFd; ++i) {
        server.pollOnceFramed(20,
            [&](int, const gw::WireRequest&) {},
            [&](int fd) { closedFd = fd; });
    }
    EXPECT_EQ(closedFd, seenFd);

    // Writing to the dead fd now reports failure.
    EXPECT_FALSE(server.writeTo(seenFd, &resp, sizeof(resp)));

    server.close();
}
