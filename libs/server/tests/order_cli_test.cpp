// ======================================================================
//  libs/server/tests/order_cli_test.cpp
//  Parser/formatter for the CLI — pure, no sockets.
// ======================================================================
#include "exchange/server/order_cli.hpp"

#include <gtest/gtest.h>

namespace srv = exchange::server;
namespace gw = exchange::gateway;

TEST(OrderCli, ParsesNewOrder) {
    auto r = srv::parseCommand("new 7 buy 1.0150 100 2 55", /*autoId=*/999);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.req.type, static_cast<std::uint16_t>(gw::MsgType::NewOrder));
    EXPECT_EQ(r.req.symbol, 7u);
    EXPECT_EQ(r.req.side, 0u);                 // buy
    EXPECT_EQ(r.req.priceTicks, 10150);        // 1.0150 * 1e4
    EXPECT_EQ(r.req.qty, 100u);
    EXPECT_EQ(r.req.clientId, 2u);
    EXPECT_EQ(r.req.orderId, 55u);
}

TEST(OrderCli, NewOrderDefaultsClientAndAutoId) {
    auto r = srv::parseCommand("new 0 sell 2.5 10", /*autoId=*/42);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.req.side, 1u);                  // sell
    EXPECT_EQ(r.req.priceTicks, 25000);
    EXPECT_EQ(r.req.clientId, 1u);              // default
    EXPECT_EQ(r.req.orderId, 42u);             // autoId
}

TEST(OrderCli, ParsesCancel) {
    auto r = srv::parseCommand("cancel 55 7 buy 1.0150 100 2", 0);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.req.type, static_cast<std::uint16_t>(gw::MsgType::Cancel));
    EXPECT_EQ(r.req.orderId, 55u);
    EXPECT_EQ(r.req.symbol, 7u);
}

TEST(OrderCli, RejectsBadInput) {
    EXPECT_FALSE(srv::parseCommand("", 1).ok);
    EXPECT_FALSE(srv::parseCommand("frobnicate", 1).ok);
    EXPECT_FALSE(srv::parseCommand("new 7 buy", 1).ok);       // too few
    EXPECT_FALSE(srv::parseCommand("new 7 up 1.0 10", 1).ok); // bad side
    EXPECT_FALSE(srv::parseCommand("new 7 buy x 10", 1).ok);  // bad price
}

TEST(OrderCli, FormatsResponse) {
    gw::WireResponse resp = gw::makeResponse(/*status=*/0, /*id=*/55, /*filled=*/40, /*resting=*/60);
    EXPECT_EQ(srv::formatResponse(resp), "id=55  ACCEPTED  filled=40  resting=60");
    gw::WireResponse rej = gw::makeResponse(7, 9, 0, 0);
    EXPECT_EQ(srv::formatResponse(rej), "id=9  REJECT:unknown-account  filled=0  resting=0");
}

TEST(OrderCli, ParsesBookQuery) {
    auto r = srv::parseCommand("book 7", 0);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_TRUE(r.isQuery);
    EXPECT_EQ(r.req.type, static_cast<std::uint16_t>(gw::MsgType::Query));
    EXPECT_EQ(r.req.symbol, 7u);
}

TEST(OrderCli, FormatsSnapshotLadder) {
    gw::BookSnapshot snap{};
    snap.symbol = 7; snap.volume = 100; snap.vwap = 1.0345;
    snap.numBids = 2; snap.numAsks = 1;
    snap.bids[0] = {10000, 10}; snap.bids[1] = {9900, 5};
    snap.asks[0] = {10500, 8};
    snap.lastTicks = 10400; snap.lastQty = 2;
    const auto str = srv::formatSnapshot(snap);
    EXPECT_NE(str.find("ASK 1.05 x 8"), std::string::npos);
    EXPECT_NE(str.find("BID 1 x 10"), std::string::npos);
    EXPECT_NE(str.find("BID 0.99 x 5"), std::string::npos);
    EXPECT_NE(str.find("vwap 1.0345"), std::string::npos);
}

TEST(OrderCli, RandomOrderInBand) {
    std::uint64_t rng = 0x1234'5678'9abc'def0ull;
    for (int i = 0; i < 1000; ++i) {
        const auto r = srv::randomOrder(static_cast<std::uint64_t>(i), 7, 1, rng);
        EXPECT_EQ(r.type, static_cast<std::uint16_t>(gw::MsgType::NewOrder));
        EXPECT_LE(r.side, 1u);
        EXPECT_GE(r.priceTicks, 1);
        EXPECT_LE(r.priceTicks, 16383);
        EXPECT_GE(r.qty, 1u);
        EXPECT_LE(r.qty, 50u);
    }
}

TEST(OrderCli, ParsesStatus) {
    auto r = srv::parseCommand("status", 0);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_TRUE(r.isStatus);
    EXPECT_EQ(r.req.type, static_cast<std::uint16_t>(gw::MsgType::Status));
}

TEST(OrderCli, FormatsStatus) {
    gw::StatusResponse st{};
    st.shards = 4; st.uptimeSec = 12; st.ordersReceived = 100; st.accepted = 90;
    st.rejected = 10; st.subscribers = 2;
    const auto s = srv::formatStatus(st);
    EXPECT_NE(s.find("4 shards"), std::string::npos);
    EXPECT_NE(s.find("received : 100"), std::string::npos);
    EXPECT_NE(s.find("accepted        : 90"), std::string::npos);
}

TEST(OrderCli, ParsesTimeInForceKeyword) {
    // default -> GTC (0)
    auto a = srv::parseCommand("new 1 buy 1.0000 10", 7);
    ASSERT_TRUE(a.ok);
    EXPECT_EQ(a.req.timeInForce, 0);

    // ioc with no client/id
    auto b = srv::parseCommand("new 1 buy 1.0000 10 ioc", 7);
    ASSERT_TRUE(b.ok);
    EXPECT_EQ(b.req.timeInForce, 1);
    EXPECT_EQ(b.req.clientId, 1u);
    EXPECT_EQ(b.req.orderId, 7u);

    // client + id + fok, keyword last
    auto c = srv::parseCommand("new 2 sell 1.0000 5 7 99 fok", 7);
    ASSERT_TRUE(c.ok);
    EXPECT_EQ(c.req.timeInForce, 2);
    EXPECT_EQ(c.req.clientId, 7u);
    EXPECT_EQ(c.req.orderId, 99u);
}
