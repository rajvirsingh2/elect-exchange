// ======================================================================
//  libs/persistence/tests/event_log_test.cpp
//  Contract for the append-only event log: monotonic seq, record layout,
//  byte-identical file round-trip, ordered replay, fold-to-state, and the
//  OrderBook -> log integration (matcher emits trades into the log).
// ======================================================================
#include "exchange/persistence/event_log.hpp"
#include "exchange/persistence/events.hpp"

#include "exchange/matching/order_book.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <map>
#include <vector>

namespace p = exchange::persistence;
namespace mt = exchange::matching;

namespace {

p::NewOrderPayload newOrder(std::uint64_t id, std::uint64_t client, std::uint8_t side,
                            std::int64_t px, std::uint64_t qty) {
    return p::NewOrderPayload{id, client, /*symbol=*/7, side, /*limit=*/0, 0, px, qty};
}

std::filesystem::path tmpFile(const char* name) {
    return std::filesystem::temp_directory_path() / name;
}

}  // namespace

TEST(EventLog, AppendAssignsMonotonicGapFreeSeq) {
    p::EventLog log;
    const auto s0 = log.append(p::EventType::NewOrder, 1, 1000, newOrder(1, 1, 0, 100, 10));
    const auto s1 = log.append(p::EventType::NewOrder, 1, 1001, newOrder(2, 1, 1, 101, 5));
    EXPECT_EQ(s0, 0u);
    EXPECT_EQ(s1, 1u);
    EXPECT_EQ(log.recordCount(), 2u);
    EXPECT_EQ(log.nextSeq(), 2u);
}

TEST(EventLog, RespectsStartSeq) {
    p::EventLog log{100};
    EXPECT_EQ(log.append(p::EventType::TradeExecuted, 1, 1, p::TradePayload{1, 2, 100, 5}), 100u);
    EXPECT_EQ(log.nextSeq(), 101u);
}

TEST(EventLog, BytesSizeMatchesRecordLayout) {
    p::EventLog log;
    log.append(p::EventType::NewOrder, 1, 1, newOrder(1, 1, 0, 100, 10));      // 24 + 40
    log.append(p::EventType::TradeExecuted, 1, 2, p::TradePayload{1, 2, 100, 5});  // 24 + 32
    EXPECT_EQ(log.bytes().size(), (24u + 40u) + (24u + 32u));
}

TEST(EventLog, ReplayYieldsRecordsInOrder) {
    p::EventLog log;
    log.append(p::EventType::NewOrder, 1, 10, newOrder(1, 1, 0, 100, 10));
    log.append(p::EventType::TradeExecuted, 1, 11, p::TradePayload{1, 2, 100, 4});
    log.append(p::EventType::OrderCancelled, 1, 12, p::CancelPayload{1, 6});

    std::vector<std::uint16_t> types;
    std::vector<std::uint64_t> seqs;
    log.replay([&](const p::EventHeader& h, std::span<const std::byte>) {
        types.push_back(h.type);
        seqs.push_back(h.seq);
    });
    ASSERT_EQ(types.size(), 3u);
    EXPECT_EQ(types[0], static_cast<std::uint16_t>(p::EventType::NewOrder));
    EXPECT_EQ(types[1], static_cast<std::uint16_t>(p::EventType::TradeExecuted));
    EXPECT_EQ(types[2], static_cast<std::uint16_t>(p::EventType::OrderCancelled));
    EXPECT_EQ(seqs[0], 0u);
    EXPECT_EQ(seqs[2], 2u);
}

TEST(EventLog, DecodeRoundTripsPayload) {
    p::EventLog log;
    log.append(p::EventType::TradeExecuted, 1, 1, p::TradePayload{11, 22, 12345, 7});
    p::TradePayload got{};
    log.replay([&](const p::EventHeader&, std::span<const std::byte> pay) {
        got = p::EventLog::decode<p::TradePayload>(pay);
    });
    EXPECT_EQ(got.makerId, 11u);
    EXPECT_EQ(got.takerId, 22u);
    EXPECT_EQ(got.priceTicks, 12345);
    EXPECT_EQ(got.qty, 7u);
}

TEST(EventLog, FileRoundTripIsByteIdentical) {
    p::EventLog log;
    log.append(p::EventType::NewOrder, 1, 1, newOrder(1, 1, 0, 100, 10));
    log.append(p::EventType::TradeExecuted, 1, 2, p::TradePayload{1, 2, 100, 5});

    const auto path = tmpFile("elect_eventlog_rt.bin");
    ASSERT_TRUE(log.writeToFile(path));
    const p::EventLog loaded = p::EventLog::loadFromFile(path);

    EXPECT_EQ(loaded.recordCount(), log.recordCount());
    EXPECT_EQ(loaded.nextSeq(), log.nextSeq());
    ASSERT_EQ(loaded.bytes().size(), log.bytes().size());
    EXPECT_EQ(std::memcmp(loaded.bytes().data(), log.bytes().data(), log.bytes().size()), 0);
    std::filesystem::remove(path);
}

// Event sourcing: fold the stream into per-client net position.
TEST(EventLog, ReplayReconstructsStateByFolding) {
    p::EventLog log;
    // client 1 buys 10 @100 (maker=resting), client 2 sells into it via trade.
    log.append(p::EventType::TradeExecuted, 1, 1, p::TradePayload{/*maker*/1, /*taker*/2, 100, 6});
    log.append(p::EventType::TradeExecuted, 1, 2, p::TradePayload{1, 2, 100, 4});

    // Fold: maker accrues +qty (bought passively), taker -qty (sold), say.
    std::map<std::uint64_t, std::int64_t> pos;
    log.replay([&](const p::EventHeader& h, std::span<const std::byte> pay) {
        if (h.type == static_cast<std::uint16_t>(p::EventType::TradeExecuted)) {
            const auto t = p::EventLog::decode<p::TradePayload>(pay);
            pos[t.makerId] += static_cast<std::int64_t>(t.qty);
            pos[t.takerId] -= static_cast<std::int64_t>(t.qty);
        }
    });
    EXPECT_EQ(pos[1], 10);   // maker bought 10 total
    EXPECT_EQ(pos[2], -10);  // taker sold 10 total
}

TEST(EventLog, ReplayStopsAtTruncatedTail) {
    p::EventLog log;
    log.append(p::EventType::NewOrder, 1, 1, newOrder(1, 1, 0, 100, 10));
    log.append(p::EventType::TradeExecuted, 1, 2, p::TradePayload{1, 2, 100, 5});
    const auto path = tmpFile("elect_eventlog_trunc.bin");
    ASSERT_TRUE(log.writeToFile(path));

    // Chop the last 8 bytes -> partial final record.
    const auto full = std::filesystem::file_size(path);
    std::filesystem::resize_file(path, full - 8);

    const p::EventLog loaded = p::EventLog::loadFromFile(path);
    EXPECT_EQ(loaded.recordCount(), 1u);   // only the first intact record survives
    std::filesystem::remove(path);
}

// Integration: the matcher emits TRADE_EXECUTED straight into the log via
// its TradeSink, then a cold replay recovers exactly those trades.
TEST(EventLog, OrderBookEmitsTradesIntoLog) {
    p::EventLog log;
    mt::OrderBook<1024, 64> book{mt::Price::fromTicks(0)};

    std::uint64_t ts = 1;
    auto sink = [&](const mt::Trade& t) {
        log.append(p::EventType::TradeExecuted, 1, ts++,
                   p::TradePayload{static_cast<std::uint64_t>(t.makerId),
                                   static_cast<std::uint64_t>(t.takerId),
                                   t.price.ticks(), t.qty.value()});
    };

    book.addLimit(mt::NewOrder{mt::OrderId{1}, mt::ClientId{1}, mt::Side::Sell,
                               mt::Price::fromTicks(100), mt::Quantity{5}}, sink);
    book.addLimit(mt::NewOrder{mt::OrderId{2}, mt::ClientId{2}, mt::Side::Buy,
                               mt::Price::fromTicks(100), mt::Quantity{5}}, sink);

    ASSERT_EQ(log.recordCount(), 1u);
    p::TradePayload tr{};
    log.replay([&](const p::EventHeader&, std::span<const std::byte> pay) {
        tr = p::EventLog::decode<p::TradePayload>(pay);
    });
    EXPECT_EQ(tr.makerId, 1u);
    EXPECT_EQ(tr.takerId, 2u);
    EXPECT_EQ(tr.priceTicks, 100);
    EXPECT_EQ(tr.qty, 5u);
}
