// ======================================================================
//  apps/elect_load/main.cpp
//  Load generator: fire N random orders at a running exchange over TCP and
//  report throughput + accept rate. Uses a bounded send/recv window so the
//  socket buffers never deadlock (server replies are drained as we go).
//  Usage:  elect_load [host] [port] [count] [symbol] [client]
// ======================================================================
#include "exchange/server/order_cli.hpp"
#include "exchange/gateway/protocol.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace srv = exchange::server;
namespace gw  = exchange::gateway;

namespace {
int connectTo(const char* host, std::uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    int one = 1; ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_port = htons(port);
    if (::inet_pton(AF_INET, host, &a.sin_addr) != 1) { ::close(fd); return -1; }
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
bool readAll(int fd, void* p, std::size_t n) {
    auto* b = static_cast<std::byte*>(p);
    for (std::size_t off = 0; off < n;) {
        const ssize_t r = ::read(fd, b + off, n - off);
        if (r <= 0) return false;
        off += static_cast<std::size_t>(r);
    }
    return true;
}
}  // namespace

int main(int argc, char** argv) {
    const char*         host   = (argc > 1) ? argv[1] : "127.0.0.1";
    const std::uint16_t port   = (argc > 2) ? static_cast<std::uint16_t>(std::atoi(argv[2])) : 9000;
    const std::uint64_t count  = (argc > 3) ? std::strtoull(argv[3], nullptr, 10) : 100000;
    const std::uint32_t symbol = (argc > 4) ? static_cast<std::uint32_t>(std::atoi(argv[4])) : 7;
    const std::uint64_t client = (argc > 5) ? std::strtoull(argv[5], nullptr, 10) : 1;

    const int fd = connectTo(host, port);
    if (fd < 0) { std::fprintf(stderr, "cannot connect to %s:%u\n", host, port); return 1; }
    std::printf("firing %llu orders at %s:%u (symbol %u, client %llu)...\n",
                (unsigned long long)count, host, port, symbol, (unsigned long long)client);

    constexpr std::uint64_t kWindow = 256;   // max orders in flight
    std::uint64_t rng = 0x9e37'79b9'7f4a'7c15ull ^ client;
    std::uint64_t accepted = 0, rejected = 0;

    const auto t0 = std::chrono::steady_clock::now();
    std::uint64_t sent = 0;
    while (sent < count) {
        const std::uint64_t batch = std::min(kWindow, count - sent);
        for (std::uint64_t i = 0; i < batch; ++i) {
            const gw::WireRequest req = srv::randomOrder(sent + i + 1, symbol, client, rng);
            if (!writeAll(fd, &req, sizeof(req))) { std::fprintf(stderr, "send failed\n"); return 1; }
        }
        for (std::uint64_t i = 0; i < batch; ++i) {
            gw::WireResponse resp{};
            if (!readAll(fd, &resp, sizeof(resp))) { std::fprintf(stderr, "recv failed\n"); return 1; }
            if (resp.status == 0) ++accepted; else ++rejected;
        }
        sent += batch;
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double secs = std::chrono::duration<double>(t1 - t0).count();

    std::printf("done: %llu orders in %.3f s\n", (unsigned long long)count, secs);
    std::printf("  throughput : %.0f orders/sec\n", static_cast<double>(count) / secs);
    std::printf("  round-trip : %.3f us/order (incl. network + matching)\n",
                secs * 1e6 / static_cast<double>(count));
    std::printf("  accepted   : %llu   rejected : %llu\n",
                (unsigned long long)accepted, (unsigned long long)rejected);

    // --- per-order round-trip latency: sequential ping-pong sample ---------
    constexpr std::uint64_t kLat = 2000;
    std::vector<double> us;
    us.reserve(kLat);
    for (std::uint64_t i = 0; i < kLat; ++i) {
        const gw::WireRequest req = srv::randomOrder(count + i + 1, symbol, client, rng);
        const auto s = std::chrono::steady_clock::now();
        if (!writeAll(fd, &req, sizeof(req))) break;
        gw::WireResponse resp{};
        if (!readAll(fd, &resp, sizeof(resp))) break;
        const auto e = std::chrono::steady_clock::now();
        us.push_back(std::chrono::duration<double, std::micro>(e - s).count());
    }
    if (!us.empty()) {
        std::sort(us.begin(), us.end());
        const auto pct = [&](double p) {
            auto idx = static_cast<std::size_t>(p * static_cast<double>(us.size()));
            if (idx >= us.size()) idx = us.size() - 1;
            return us[idx];
        };
        double sum = 0; for (double v : us) sum += v;
        std::printf("round-trip latency over %zu ping-pong orders (us):\n", us.size());
        std::printf("  min %.1f  p50 %.1f  p99 %.1f  p99.9 %.1f  max %.1f  mean %.1f\n",
                    us.front(), pct(0.50), pct(0.99), pct(0.999), us.back(),
                    sum / static_cast<double>(us.size()));
    }
    ::close(fd);
    return 0;
}
