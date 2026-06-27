// ======================================================================
//  libs/runtime/tests/threaded_exchange_test.cpp
//  The full assembly: a real TCP client drives a gateway thread that hands
//  orders to a separate pinned matching thread over lock-free SpscRings,
//  and fills come back over the wire. Three threads (client + gateway +
//  matcher), no locks on the order path.
// ======================================================================
#include "exchange/runtime/threaded_exchange.hpp"

#include "exchange/engine/engine.hpp"

#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <thread>

namespace rt = exchange::runtime;
namespace gw = exchange::gateway;
namespace eng = exchange::engine;
using exchange::core::ClientId;
using exchange::core::Price;

using TestEngine   = eng::Engine<1024, 8192>;
using Exchange     = rt::ThreadedExchange<TestEngine, 2048>;

namespace {
gw::WireRequest newOrder(std::uint64_t id, std::uint64_t client, std::uint8_t side,
                         std::int64_t px, std::uint64_t qty) {
    gw::WireRequest r{};
    r.type = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
    r.version = 1; r.orderId = id; r.clientId = client;
    r.side = side; r.priceTicks = px; r.qty = qty;
    return r;
}
int connectLoopback(std::uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = htons(port);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0) { ::close(fd); return -1; }
    return fd;
}
bool writeAll(int fd, const void* p, std::size_t n) {
    const auto* b = static_cast<const std::byte*>(p);
    for (std::size_t off = 0; off < n;) {
        const ssize_t w = ::write(fd, b + off, n - off);
        if (w <= 0) return false;
        off += static_cast<std::size_t>(w);
    }
    return true;
}
bool readFull(int fd, void* p, std::size_t n) {
    auto* b = static_cast<std::byte*>(p);
    for (std::size_t off = 0; off < n;) {
        const ssize_t g = ::read(fd, b + off, n - off);
        if (g <= 0) return false;
        off += static_cast<std::size_t>(g);
    }
    return true;
}
}  // namespace

TEST(ThreadedExchange, ClientOverTcpDrivesPinnedMatcher) {
    constexpr std::uint64_t kBuys = 1000;

    auto ex = std::make_unique<Exchange>(Price::fromTicks(10'000));
    ex->engine().registerAccount(ClientId{1}, exchange::risk::Limits{});
    ex->engine().registerAccount(ClientId{2}, exchange::risk::Limits{});
    ASSERT_TRUE(ex->start(0));
    const std::uint16_t port = ex->port();

    std::atomic<bool> stop{false};
    std::thread matcher([&] { ex->runMatching(stop, /*pinCore=*/-1); });
    std::thread gateway([&] { ex->runGateway(stop, /*timeoutMs=*/2); });

    const int cfd = connectLoopback(port);
    ASSERT_GE(cfd, 0);

    // 1 resting ask (client1) deep enough for every buy, then kBuys buys.
    const gw::WireRequest ask = newOrder(1, 1, /*sell*/ 1, 10'100, kBuys);
    ASSERT_TRUE(writeAll(cfd, &ask, sizeof(ask)));
    for (std::uint64_t i = 0; i < kBuys; ++i) {
        const gw::WireRequest buy = newOrder(i + 2, 2, /*buy*/ 0, 10'100, 1);
        ASSERT_TRUE(writeAll(cfd, &buy, sizeof(buy)));
    }

    // Read all 1 + kBuys responses (replies preserve submit order per socket).
    gw::WireResponse first{};
    ASSERT_TRUE(readFull(cfd, &first, sizeof(first)));
    EXPECT_EQ(first.status, 0);
    EXPECT_EQ(first.restingQty, kBuys);

    std::uint64_t fills = 0;
    for (std::uint64_t i = 0; i < kBuys; ++i) {
        gw::WireResponse r{};
        ASSERT_TRUE(readFull(cfd, &r, sizeof(r)));
        EXPECT_EQ(r.status, 0);
        fills += r.filledQty;
    }
    EXPECT_EQ(fills, kBuys);   // every buy filled over the wire

    stop.store(true);
    matcher.join();
    gateway.join();
    ::close(cfd);
    ex->close();

    // Engine state (read after threads joined) reflects the whole session.
    EXPECT_EQ(ex->engine().marketData().totalVolume(), kBuys);
    EXPECT_EQ(ex->engine().risk().position(ClientId{2}), static_cast<std::int64_t>(kBuys));
    EXPECT_EQ(ex->engine().risk().position(ClientId{1}), -static_cast<std::int64_t>(kBuys));
}
