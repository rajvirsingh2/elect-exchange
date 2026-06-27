// ======================================================================
//  exchange/gateway/epoll_server.hpp
//  Minimal non-blocking epoll TCP server for the order-entry gateway.
//  Linux only (the project targets Linux epoll). Each connection owns a
//  FrameAssembler<WireRequest>; complete frames are handed to a handler
//  that returns a WireResponse, written straight back to the client.
//
//  Single-threaded reactor: in production it pins to a gateway core and
//  forwards decoded orders to the matching shard via an SpscRing. Here the
//  handler is supplied by the caller so the loop is fully testable over a
//  loopback socket.
// ======================================================================
#pragma once

#include "exchange/gateway/frame.hpp"
#include "exchange/gateway/protocol.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <span>
#include <unordered_map>
#include <utility>

namespace exchange::gateway {

class EpollServer {
  public:
    EpollServer() = default;
    EpollServer(const EpollServer&) = delete;
    EpollServer& operator=(const EpollServer&) = delete;
    ~EpollServer() { close(); }

    // Bind+listen on `port` (0 = OS-assigned ephemeral; read back via port()).
    // Returns false on any syscall failure.
    bool start(std::uint16_t port) {
        listenFd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
        if (listenFd_ < 0) return false;

        int one = 1;
        ::setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

        sockaddr_in addr{};
        addr.sin_family      = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port        = htons(port);
        if (::bind(listenFd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
            close();
            return false;
        }
        if (::listen(listenFd_, kBacklog) < 0) { close(); return false; }

        socklen_t alen = sizeof(addr);
        if (::getsockname(listenFd_, reinterpret_cast<sockaddr*>(&addr), &alen) == 0) {
            port_ = ntohs(addr.sin_port);
        }

        epfd_ = ::epoll_create1(0);
        if (epfd_ < 0) { close(); return false; }
        return addToEpoll(listenFd_);
    }

    [[nodiscard]] std::uint16_t port() const noexcept { return port_; }
    [[nodiscard]] bool          running() const noexcept { return epfd_ >= 0; }

    // Decode frames and reply inline via handler(req) -> WireResponse.
    template <typename Handler>
    int pollOnce(int timeoutMs, Handler&& handler) {
        auto act = [&](int fd, const WireRequest& req) {
            const WireResponse resp = handler(req);
            writeAll(fd, &resp, sizeof(resp));
        };
        return pollLoop(timeoutMs, act, [](int) {});
    }

    // Decode frames and hand each to onFrame(fd, req); the caller replies
    // later via writeTo() (used by the threaded assembly: enqueue to a ring).
    template <typename OnFrame>
    int pollOnceFramed(int timeoutMs, OnFrame&& onFrame) {
        return pollLoop(timeoutMs, onFrame, [](int) {});
    }

    // Overload that also reports each connection the server drops (peer closed),
    // so the caller can purge that fd from its own bookkeeping (e.g. a
    // market-data subscriber set). onClose(fd) is invoked after the fd is closed.
    template <typename OnFrame, typename OnClose>
    int pollOnceFramed(int timeoutMs, OnFrame&& onFrame, OnClose&& onClose) {
        return pollLoop(timeoutMs, onFrame, onClose);
    }

    // Send raw bytes to a specific connection (used after async matching).
    // Returns false if the peer is gone, so the caller can purge the fd.
    bool writeTo(int fd, const void* data, std::size_t len) {
        return writeAll(fd, data, len);
    }
    bool writeTo(int fd, const WireResponse& resp) {
        return writeTo(fd, &resp, sizeof(resp));
    }

    void close() noexcept {
        for (auto& [fd, asm_] : conns_) { ::close(fd); }
        conns_.clear();
        if (listenFd_ >= 0) { ::close(listenFd_); listenFd_ = -1; }
        if (epfd_ >= 0)     { ::close(epfd_);     epfd_ = -1; }
        port_ = 0;
    }

  private:
    static constexpr int         kBacklog   = 128;
    static constexpr int         kMaxEvents = 64;

    bool addToEpoll(int fd) {
        epoll_event ev{};
        ev.events  = EPOLLIN;
        ev.data.fd = fd;
        return ::epoll_ctl(epfd_, EPOLL_CTL_ADD, fd, &ev) == 0;
    }

    template <typename PerFrame, typename OnClose>
    int pollLoop(int timeoutMs, PerFrame&& perFrame, OnClose&& onClose) {
        std::array<epoll_event, kMaxEvents> events{};
        const int n = ::epoll_wait(epfd_, events.data(), kMaxEvents, timeoutMs);
        if (n < 0) return -1;
        for (int i = 0; i < n; ++i) {
            const int fd = events[static_cast<std::size_t>(i)].data.fd;
            if (fd == listenFd_) acceptAll();
            else serviceClient(fd, perFrame, onClose);
        }
        return n;
    }

    void acceptAll() {
        for (;;) {
            const int cfd = ::accept4(listenFd_, nullptr, nullptr, SOCK_NONBLOCK);
            if (cfd < 0) break;   // EAGAIN: drained the accept queue
            int one = 1;
            ::setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
            if (addToEpoll(cfd)) {
                conns_.try_emplace(cfd);
            } else {
                ::close(cfd);
            }
        }
    }

    template <typename PerFrame, typename OnClose>
    void serviceClient(int fd, PerFrame& perFrame, OnClose& onClose) {
        auto it = conns_.find(fd);
        if (it == conns_.end()) return;

        std::array<std::byte, 4096> rbuf{};
        for (;;) {
            const ssize_t got = ::read(fd, rbuf.data(), rbuf.size());
            if (got > 0) {
                it->second.feed(std::span<const std::byte>{rbuf.data(),
                                                           static_cast<std::size_t>(got)},
                                [&](const WireRequest& req) { perFrame(fd, req); });
                continue;
            }
            if (got == 0) { dropClient(fd); onClose(fd); return; }   // peer closed
            if (got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            if (got < 0 && errno == EINTR) continue;
            dropClient(fd); onClose(fd); return;                    // hard read error
        }
    }

    void dropClient(int fd) {
        ::epoll_ctl(epfd_, EPOLL_CTL_DEL, fd, nullptr);
        ::close(fd);
        conns_.erase(fd);
    }

    // Returns true if every byte was written; false on a hard error (e.g. the
    // peer hung up -> EPIPE). Callers can use the result to drop a dead fd.
    static bool writeAll(int fd, const void* data, std::size_t len) {
        const auto* p = static_cast<const std::byte*>(data);
        std::size_t off = 0;
        while (off < len) {
            const ssize_t w = ::write(fd, p + off, len - off);
            if (w > 0) { off += static_cast<std::size_t>(w); continue; }
            if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                continue;        // transient: socket buffer full / interrupted
            return false;        // EPIPE / ECONNRESET / closed fd
        }
        return true;
    }

    int           listenFd_{-1};
    int           epfd_{-1};
    std::uint16_t port_{0};
    std::unordered_map<int, FrameAssembler<WireRequest>> conns_{};
};

}  // namespace exchange::gateway
