// ======================================================================
//  apps/exchange_gateway/main.cpp
//  Long-running MULTI-SYMBOL networked exchange. One epoll gateway thread
//  routes each order to its symbol's shard (symbol % NumShards); each shard
//  is an independent matching thread with its own book, on its own core.
//  Usage:  exchange_gateway [port] [logbase]   (default 9000  events)
//  Stop:   Ctrl-C  (each shard's event log is written to <logbase>.<n>)
// ======================================================================
#include "exchange/gateway/epoll_server.hpp"
#include "exchange/runtime/sharded_matcher.hpp"
#include "exchange/engine/engine.hpp"
#include "exchange/risk/global_credit.hpp"

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <chrono>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace gw  = exchange::gateway;
namespace rt  = exchange::runtime;
namespace eng = exchange::engine;
using exchange::core::ClientId;
using exchange::core::Price;

// 4 shards. Per shard: 16384 tick levels (prices 0.0000..1.6383), 8192 orders.
constexpr std::size_t kShards = 4;
using Sharded = rt::ShardedMatcher<eng::Engine<16384, 8192>, 4096, kShards>;

namespace {
std::atomic<bool> g_stop{false};
void onSignal(int) { g_stop.store(true); }
}  // namespace

int main(int argc, char** argv) {
    const std::uint16_t port    = (argc > 1) ? static_cast<std::uint16_t>(std::atoi(argv[1])) : 9000;
    const std::string   logBase = (argc > 2) ? argv[2] : "events";
    const std::int64_t  creditLimit = (argc > 3) ? std::atoll(argv[3]) : 5'000'000;

    auto sh = std::make_unique<Sharded>(Price::fromTicks(0));
    exchange::risk::GlobalCreditRisk<32> credit;   // cross-shard open-notional cap
    for (std::uint64_t c = 1; c <= 16; ++c) {
        sh->registerAccount(ClientId{c}, exchange::risk::Limits{});   // per-shard checks
        credit.registerAccount(c, creditLimit);                      // global $ cap
    }
    // Track reserved notional per live order (gateway thread only -> no lock).
    struct Reserved { std::uint64_t client; std::int64_t price; std::int64_t held; };
    std::unordered_map<std::uint64_t, Reserved> reservedByOrder;
    std::unordered_map<std::uint32_t, std::vector<int>> subscribers;  // symbol -> watcher fds
    std::uint64_t ordersReceived = 0, accepted = 0, rejected = 0;
    const auto bootTime = std::chrono::steady_clock::now();

    gw::EpollServer server;
    if (!server.start(port)) {
        std::fprintf(stderr, "failed to bind port %u\n", port);
        return 1;
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::signal(SIGPIPE, SIG_IGN);

    // One matching thread per shard.
    std::vector<std::thread> matchers;
    for (std::size_t i = 0; i < kShards; ++i) {
        matchers.emplace_back([&, i] { sh->runShard(i, g_stop, /*pinCore=*/-1); });
    }

    std::printf("=== Elect Exchange — listening on port %u ===\n", server.port());
    std::printf("shards: %zu  (symbol routes to shard = symbol %% %zu)\n", kShards, kShards);
    std::printf("accounts: clientId 1..16   price band: 0.0000 .. 1.6383\n");
    std::printf("global credit limit: %lld ticks per client\n", (long long)creditLimit);
    std::printf("(gateway: 1ms poll; latency is poll-bound on shared cores, engine is ns)\n");
    std::printf("Ctrl-C to stop. Per-shard event logs -> %s.0 .. %s.%zu\n",
                logBase.c_str(), logBase.c_str(), kShards - 1);
    std::fflush(stdout);

    // Gateway loop on the main thread: decode -> route by symbol; flush replies.
    while (!g_stop.load(std::memory_order_relaxed)) {
        server.pollOnceFramed(1, [&](int fd, const gw::WireRequest& req) {
            if (req.type == static_cast<std::uint16_t>(gw::MsgType::Status)) {
                std::uint64_t subCount = 0;
                for (const auto& [sym, fds] : subscribers) subCount += fds.size();
                const auto up = std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::steady_clock::now() - bootTime).count();
                gw::StatusResponse st{};
                st.kind = 3; st.shards = static_cast<std::uint32_t>(kShards);
                st.uptimeSec = static_cast<std::uint64_t>(up);
                st.ordersReceived = ordersReceived; st.accepted = accepted; st.rejected = rejected;
                st.subscribers = subCount;
                server.writeTo(fd, &st, sizeof(st));
                return;
            }
            if (req.type == static_cast<std::uint16_t>(gw::MsgType::Subscribe)) {
                subscribers[req.symbol].push_back(fd);
                sh->worker(req.symbol).enableBroadcast();   // start streaming this shard
                gw::WireRequest q = req;
                q.type = static_cast<std::uint16_t>(gw::MsgType::Query);   // initial snapshot
                while (!sh->route(static_cast<std::uint64_t>(fd), q)) rt::cpuRelax();
                return;
            }
            if (req.type == static_cast<std::uint16_t>(gw::MsgType::NewOrder)) {
                ++ordersReceived;
                const std::int64_t notional = req.priceTicks * static_cast<std::int64_t>(req.qty);
                if (!credit.reserve(req.clientId, notional)) {
                    ++rejected;
                    const gw::WireResponse rej = gw::makeResponse(/*CreditLimit=*/5, req.orderId, 0, 0);
                    server.writeTo(fd, rej);   // rejected before the book
                    return;
                }
                reservedByOrder[req.orderId] = {req.clientId, req.priceTicks, notional};
            }
            while (!sh->route(static_cast<std::uint64_t>(fd), req)) rt::cpuRelax();
        },
        // onClose: a peer hung up — purge it from every subscriber set so we
        // never fan market data to a stale (or recycled) fd.
        [&](int fd) {
            for (auto& [sym, fds] : subscribers) {
                fds.erase(std::remove(fds.begin(), fds.end(), fd), fds.end());
            }
        });
        for (std::size_t i = 0; i < kShards; ++i) {
            rt::Outbound o;
            while (sh->shardAt(i).replies().pop(o)) {
                // Maker fill notices (internal): release the maker's credit, no socket write.
                if (o.len == sizeof(gw::FillNotice)) {
                    gw::FillNotice fn{};
                    std::memcpy(&fn, o.bytes.data(), sizeof(fn));
                    const auto it = reservedByOrder.find(fn.makerOrderId);
                    if (it != reservedByOrder.end()) {
                        const std::int64_t rel = fn.priceTicks * static_cast<std::int64_t>(fn.qty);
                        credit.release(it->second.client, rel);
                        it->second.held -= rel;
                        if (it->second.held <= 0) reservedByOrder.erase(it);
                    }
                    continue;   // not a client-facing frame
                }
                // Depth snapshots: broadcasts fan to subscribers; a direct one
                // (e.g. the initial subscribe reply) goes to its connection.
                if (o.len == sizeof(gw::BookSnapshot)) {
                    if (o.conn == rt::kBroadcastConn) {
                        gw::BookSnapshot snap{};
                        std::memcpy(&snap, o.bytes.data(), sizeof(snap));
                        const auto subs = subscribers.find(snap.symbol);
                        if (subs != subscribers.end()) {
                            auto& fds = subs->second;
                            // Fan out; drop any subscriber whose socket is gone.
                            fds.erase(std::remove_if(fds.begin(), fds.end(),
                                [&](int wfd) {
                                    return !server.writeTo(wfd, o.bytes.data(), o.len);
                                }), fds.end());
                        }
                    } else {
                        server.writeTo(static_cast<int>(o.conn), o.bytes.data(), o.len);
                    }
                    continue;
                }
                // Order acks (32B) reconcile reserved credit; snapshots pass through.
                if (o.len == sizeof(gw::WireResponse)) {
                    const gw::WireResponse resp = o.response();
                    if (resp.status == 0) ++accepted; else ++rejected;
                    const auto it = reservedByOrder.find(resp.orderId);
                    if (it != reservedByOrder.end()) {
                        const std::int64_t stillOpen = it->second.price *
                                                       static_cast<std::int64_t>(resp.restingQty);
                        const std::int64_t toRelease = it->second.held - stillOpen;
                        if (toRelease > 0) credit.release(it->second.client, toRelease);
                        if (stillOpen <= 0) reservedByOrder.erase(it);
                        else                it->second.held = stillOpen;
                    }
                }
                server.writeTo(static_cast<int>(o.conn), o.bytes.data(), o.len);
            }
        }
    }

    for (auto& t : matchers) t.join();

    // Persist each shard's event log (threads joined -> safe to read).
    std::size_t totalRecords = 0;
    for (std::size_t i = 0; i < kShards; ++i) {
        auto&             log  = sh->shardAt(i).engine().log();
        const std::string path = logBase + "." + std::to_string(i);
        if (log.recordCount() > 0) {
            log.writeToFile(path);
            std::printf("\nshard %zu: wrote %zu records to %s", i, log.recordCount(), path.c_str());
            totalRecords += log.recordCount();
        }
    }
    server.close();
    std::printf("\nstopped (%zu total records).\n", totalRecords);
    return 0;
}
