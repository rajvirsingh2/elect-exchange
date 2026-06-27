// ======================================================================
//  apps/elect_replay/main.cpp
//  Read a persisted event log and rebuild state from scratch — proof that
//  the append-only log is the source of truth (event sourcing).
//  Usage:  elect_replay <events.bin>
// ======================================================================
#include "exchange/persistence/event_log.hpp"
#include "exchange/persistence/replay_summary.hpp"

#include <cstdio>

namespace p = exchange::persistence;

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: elect_replay <events.bin>\n");
        return 1;
    }
    const p::EventLog log = p::EventLog::loadFromFile(argv[1]);
    if (log.recordCount() == 0) {
        std::printf("no records in %s (missing/empty)\n", argv[1]);
        return 0;
    }
    const auto s = p::summarize(log);

    std::printf("=== replay %s ===\n", argv[1]);
    std::printf("records      : %zu\n", s.total);
    std::printf("  new orders : %zu\n", s.newOrders);
    std::printf("  accepted   : %zu\n", s.accepts);
    std::printf("  trades     : %zu  (volume %llu)\n", s.trades,
                static_cast<unsigned long long>(s.tradedVolume));
    std::printf("  cancels    : %zu\n", s.cancels);
    std::printf("  rejects    : %zu\n", s.rejects);
    std::printf("reconstructed positions:\n");
    for (const auto& [client, pos] : s.position) {
        std::printf("  client %llu : %lld\n",
                    static_cast<unsigned long long>(client),
                    static_cast<long long>(pos));
    }
    return 0;
}
