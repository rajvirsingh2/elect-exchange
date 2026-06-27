// ======================================================================
//  libs/runtime/tests/matching_worker_test.cpp
//  The matching thread fed by lock-free SpscRings. step() in isolation,
//  then a real two-thread run: a worker thread drains the inbound ring and
//  produces replies while the main thread feeds orders and collects fills.
//  This exercises the Phase-1 SpscRing cross-core with the real engine.
// ======================================================================
#include "exchange/runtime/matching_worker.hpp"

#include "exchange/engine/engine.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstring>
#include <cstdint>
#include <thread>

namespace rt = exchange::runtime;
namespace gw = exchange::gateway;
namespace eng = exchange::engine;
using exchange::core::ClientId;
using exchange::core::Price;

using TestEngine = eng::Engine<1024, 8192>;
using Worker     = rt::MatchingWorker<TestEngine, 1024>;

namespace {
gw::WireRequest newOrder(std::uint64_t id, std::uint64_t client, std::uint8_t side,
                         std::int64_t px, std::uint64_t qty) {
    gw::WireRequest r{};
    r.type = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
    r.version = 1; r.orderId = id; r.clientId = client;
    r.side = side; r.priceTicks = px; r.qty = qty;
    return r;
}

// Pop the next reply of exactly `len` bytes, skipping broadcasts/notices.
inline bool popLen(Worker& w, rt::Outbound& o, std::size_t len) {
    while (w.replies().pop(o)) {
        if (o.len == len) return true;
    }
    return false;
}

}  // namespace

TEST(Affinity, PinIsBestEffort) {
    EXPECT_FALSE(rt::pinCurrentThread(-1));   // negative = no-op
    rt::pinCurrentThread(0);                  // may succeed or fail; must not crash
    rt::cpuRelax();
    SUCCEED();
}

TEST(MatchingWorker, StepProcessesOneOrderThroughRings) {
    auto w = std::make_unique<Worker>(Price::fromTicks(10'000));
    w->engine().registerAccount(ClientId{1}, exchange::risk::Limits{});
    w->engine().registerAccount(ClientId{2}, exchange::risk::Limits{});

    ASSERT_TRUE(w->inbound().push(rt::Inbound{/*conn=*/1, newOrder(1, 1, /*sell*/ 1, 10'100, 10)}));
    EXPECT_TRUE(w->step());
    rt::Outbound o{};
    ASSERT_TRUE(popLen(*w, o, sizeof(gw::WireResponse)));
    EXPECT_EQ(o.conn, 1u);
    EXPECT_EQ(o.response().status, 0);
    EXPECT_EQ(o.response().restingQty, 10u);

    ASSERT_TRUE(w->inbound().push(rt::Inbound{2, newOrder(2, 2, /*buy*/ 0, 10'100, 10)}));
    EXPECT_TRUE(w->step());
    ASSERT_TRUE(popLen(*w, o, sizeof(gw::WireResponse)));
    EXPECT_EQ(o.response().filledQty, 10u);

    EXPECT_FALSE(w->step());   // ring drained
}

// Two threads: worker drains inbound + produces replies; main produces
// inbound + drains replies. A big resting ask is consumed 1-lot at a time.
TEST(MatchingWorker, CrossThreadProcessesAllOrdersInOrder) {
    constexpr std::uint64_t kBuys = 20'000;

    auto w = std::make_unique<Worker>(Price::fromTicks(10'000));
    w->engine().registerAccount(ClientId{1}, exchange::risk::Limits{});
    w->engine().registerAccount(ClientId{2}, exchange::risk::Limits{});

    std::atomic<bool> stop{false};
    std::thread worker([&] { w->runUntilStopped(stop, /*pinCore=*/-1); });

    // Order 0: a resting ask big enough to fill every buy.
    while (!w->inbound().push(rt::Inbound{0, newOrder(1, 1, 1, 10'100, kBuys)})) rt::cpuRelax();

    std::uint64_t pushed = 1;          // buys pushed so far (ids 2..)
    std::uint64_t got    = 0;          // replies received
    std::uint64_t fills  = 0;          // buy fills observed
    bool          firstSeen = false;

    while (got < kBuys + 1) {
        if (pushed <= kBuys) {
            if (w->inbound().push(rt::Inbound{pushed + 1,
                                              newOrder(pushed + 1, 2, /*buy*/ 0, 10'100, 1)})) {
                ++pushed;
            }
        }
        rt::Outbound o{};
        if (w->replies().pop(o)) {
            if (o.len != sizeof(gw::WireResponse)) continue;  // count only order acks
            if (!firstSeen) {                 // first reply = the resting ask
                EXPECT_EQ(o.response().restingQty, kBuys);
                firstSeen = true;
            } else {
                EXPECT_EQ(o.response().status, 0);
                fills += o.response().filledQty;
            }
            ++got;
        }
    }

    stop.store(true);
    worker.join();

    EXPECT_EQ(fills, kBuys);                                   // every buy filled 1
    EXPECT_EQ(w->engine().marketData().totalVolume(), kBuys);  // engine agrees
    EXPECT_EQ(w->engine().risk().position(ClientId{2}), static_cast<std::int64_t>(kBuys));
}

// A crossing order should produce, after its ack, a FillNotice per trade so the
// gateway can release the resting maker's credit.
TEST(MatchingWorker, EmitsFillNoticeForMakerOnCross) {
    auto w = std::make_unique<Worker>(Price::fromTicks(10'000));
    w->engine().registerAccount(ClientId{1}, exchange::risk::Limits{});
    w->engine().registerAccount(ClientId{2}, exchange::risk::Limits{});

    // client1 rests an ask (id 1); client2 buys through it (id 2).
    ASSERT_TRUE(w->inbound().push(rt::Inbound{1, newOrder(1, 1, /*sell*/ 1, 10'100, 5)}));
    ASSERT_TRUE(w->step());
    rt::Outbound ack{};
    ASSERT_TRUE(popLen(*w, ack, sizeof(gw::WireResponse)));   // ask ack (32B)

    ASSERT_TRUE(w->inbound().push(rt::Inbound{2, newOrder(2, 2, /*buy*/ 0, 10'100, 5)}));
    ASSERT_TRUE(w->step());
    rt::Outbound o{};
    ASSERT_TRUE(popLen(*w, o, sizeof(gw::WireResponse)));     // buy ack
    ASSERT_TRUE(popLen(*w, o, sizeof(gw::FillNotice)));       // then the fill notice
    gw::FillNotice fn{};
    std::memcpy(&fn, o.bytes.data(), sizeof(fn));
    EXPECT_EQ(fn.kind, 2);
    EXPECT_EQ(fn.makerOrderId, 1u);                // the resting ask
    EXPECT_EQ(fn.makerClient, 1u);
    EXPECT_EQ(fn.qty, 5u);
    EXPECT_EQ(fn.priceTicks, 10'100);
}

TEST(MatchingWorker, BroadcastOnlyWhenEnabled) {
    auto w = std::make_unique<Worker>(Price::fromTicks(10'000));
    w->engine().registerAccount(ClientId{1}, exchange::risk::Limits{});

    // Not enabled: a resting order produces an ack but NO broadcast snapshot.
    ASSERT_TRUE(w->inbound().push(rt::Inbound{1, newOrder(1, 1, 0, 10'050, 5)}));
    ASSERT_TRUE(w->step());
    rt::Outbound o{};
    int snapshots = 0, acks = 0;
    while (w->replies().pop(o)) {
        if (o.len == sizeof(gw::BookSnapshot)) ++snapshots;
        else if (o.len == sizeof(gw::WireResponse)) ++acks;
    }
    EXPECT_EQ(acks, 1);
    EXPECT_EQ(snapshots, 0);                 // gated off

    // Enable, then another order should emit a broadcast snapshot.
    w->enableBroadcast();
    ASSERT_TRUE(w->inbound().push(rt::Inbound{2, newOrder(2, 1, 0, 10'060, 5)}));
    ASSERT_TRUE(w->step());
    ASSERT_TRUE(popLen(*w, o, sizeof(gw::BookSnapshot)));
    EXPECT_EQ(o.conn, rt::kBroadcastConn);
}
