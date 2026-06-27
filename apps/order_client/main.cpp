// ======================================================================
//  apps/order_client/main.cpp
//  Interactive order-entry client. Connects to the gateway over TCP and
//  sends commands typed on stdin; prints the fill report per order.
//  Usage:  order_client [host] [port]    (default 127.0.0.1 9000)
//  Commands:
//    new    <symbol> <buy|sell> <price> <qty> [client] [id]
//    cancel <id> <symbol> <buy|sell> <price> <qty> [client]
//    quit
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
#include <cstring>
#include <iostream>
#include <string>

namespace srv = exchange::server;
namespace gw  = exchange::gateway;

namespace {
int connectTo(const char* host, std::uint16_t port) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port   = htons(port);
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
    const char*        host = (argc > 1) ? argv[1] : "127.0.0.1";
    const std::uint16_t port = (argc > 2) ? static_cast<std::uint16_t>(std::atoi(argv[2])) : 9000;

    const int fd = connectTo(host, port);
    if (fd < 0) { std::fprintf(stderr, "cannot connect to %s:%u\n", host, port); return 1; }
    std::printf("connected to %s:%u. type 'quit' to exit.\n", host, port);
    std::printf("  new <symbol> <buy|sell> <price> <qty> [client] [id]\n");
    std::printf("  cancel <id> <symbol> <buy|sell> <price> <qty> [client]\n");
    std::printf("  book <symbol>\n");
    std::printf("  status\n");

    std::uint64_t autoId = 1;
    std::string   line;
    while (true) {
        std::printf("> ");
        std::fflush(stdout);
        if (!std::getline(std::cin, line)) break;
        if (line == "quit" || line == "exit") break;
        if (line.empty()) continue;

        const auto pr = srv::parseCommand(line, autoId);
        if (!pr.ok) { std::printf("  error: %s\n", pr.error.c_str()); continue; }
        ++autoId;

        if (!writeAll(fd, &pr.req, sizeof(pr.req))) { std::printf("  send failed\n"); break; }
        if (pr.isStatus) {
            gw::StatusResponse st{};
            if (!readFull(fd, &st, sizeof(st))) { std::printf("  no reply (server closed?)\n"); break; }
            std::printf("  %s\n", srv::formatStatus(st).c_str());
        } else if (pr.isQuery) {
            gw::BookSnapshot snap{};
            if (!readFull(fd, &snap, sizeof(snap))) { std::printf("  no reply (server closed?)\n"); break; }
            std::printf("%s\n", srv::formatSnapshot(snap).c_str());
        } else {
            gw::WireResponse resp{};
            if (!readFull(fd, &resp, sizeof(resp))) { std::printf("  no reply (server closed?)\n"); break; }
            std::printf("  %s\n", srv::formatResponse(resp).c_str());
        }
    }
    ::close(fd);
    return 0;
}
