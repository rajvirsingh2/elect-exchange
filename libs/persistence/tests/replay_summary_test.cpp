#include "exchange/persistence/replay_summary.hpp"
#include "exchange/persistence/event_log.hpp"
#include "exchange/persistence/events.hpp"

#include <gtest/gtest.h>

namespace p = exchange::persistence;

namespace {
p::NewOrderPayload no(std::uint64_t id, std::uint64_t client, std::uint8_t side) {
    return p::NewOrderPayload{id, client, 0, side, 0, 0, 100, 5};
}
}  // namespace

TEST(ReplaySummary, ReconstructsPositionsFromLogAlone) {
    p::EventLog log;
    // client1 rests a sell (id1), client2 buys through it (id2). Trade: maker=1, taker=2.
    log.append(p::EventType::NewOrder, 1, 1, no(1, 1, /*sell*/ 1));
    log.append(p::EventType::OrderAccepted, 1, 1, p::AckPayload{1, 5});
    log.append(p::EventType::NewOrder, 1, 2, no(2, 2, /*buy*/ 0));
    log.append(p::EventType::TradeExecuted, 1, 2, p::TradePayload{1, 2, 100, 5});

    const auto s = p::summarize(log);
    EXPECT_EQ(s.total, 4u);
    EXPECT_EQ(s.newOrders, 2u);
    EXPECT_EQ(s.trades, 1u);
    EXPECT_EQ(s.accepts, 1u);
    EXPECT_EQ(s.tradedVolume, 5u);
    EXPECT_EQ(s.position.at(1), -5);   // seller short 5
    EXPECT_EQ(s.position.at(2), 5);    // buyer long 5
}

TEST(ReplaySummary, EmptyLog) {
    p::EventLog log;
    const auto s = p::summarize(log);
    EXPECT_EQ(s.total, 0u);
    EXPECT_TRUE(s.position.empty());
}
