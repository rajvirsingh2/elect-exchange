// ======================================================================
//  apps/elect_watch/main.cpp
//  Market-data watcher: subscribe to a symbol and stream live depth
//  snapshots pushed by the server whenever the book changes. This is a
//  receive-only connection, so the byte stream is purely BookSnapshot
//  frames — no mixed framing.
//  Usage:  elect_watch [host] [port] [symbol]
// ======================================================================
#include "exchange/server/order_cli.hpp"
#include "exchange/gateway/protocol.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace srv = exchange::server;
namespace gw  = exchange::gateway;

namespace {
int connectTo(const char* host, std::uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_port = htons(port);
    if (::inet_pton(AF_INET, host, &a.sin_addr) != 1) { ::close(fd); return -1; }
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a)) < 0) { ::close(fd); return -1; }
    return fd;
}
bool readFull(int fd, void* p, std::size_t n) {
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
    const std::uint32_t symbol = (argc > 3) ? static_cast<std::uint32_t>(std::atoi(argv[3])) : 7;

    const int fd = connectTo(host, port);
    if (fd < 0) { std::fprintf(stderr, "cannot connect to %s:%u\n", host, port); return 1; }

    gw::WireRequest sub{};
    sub.type   = static_cast<std::uint16_t>(gw::MsgType::Subscribe);
    sub.symbol = symbol;
    if (::write(fd, &sub, sizeof(sub)) != static_cast<ssize_t>(sizeof(sub))) {
        std::fprintf(stderr, "subscribe failed\n"); return 1;
    }
    std::printf("watching symbol %u on %s:%u  (Ctrl-C to stop)\n", symbol, host, port);

    gw::BookSnapshot snap{};
    while (readFull(fd, &snap, sizeof(snap))) {
        std::printf("---\n%s\n", srv::formatSnapshot(snap).c_str());
        std::fflush(stdout);
    }
    std::printf("disconnected.\n");
    ::close(fd);
    return 0;
}
