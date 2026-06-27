// ======================================================================
//  libs/gateway/tests/frame_test.cpp
//  Pure framing + protocol translation. No sockets.
// ======================================================================
#include "exchange/gateway/frame.hpp"
#include "exchange/gateway/protocol.hpp"

#include <gtest/gtest.h>

#include <cstring>
#include <span>
#include <vector>

namespace gw = exchange::gateway;

namespace {
gw::WireRequest req(std::uint64_t id, std::uint8_t side, std::int64_t px, std::uint64_t qty) {
    gw::WireRequest r{};
    r.type       = static_cast<std::uint16_t>(gw::MsgType::NewOrder);
    r.version    = 1;
    r.orderId    = id;
    r.clientId   = 1;
    r.side       = side;
    r.priceTicks = px;
    r.qty        = qty;
    return r;
}
std::vector<std::byte> bytesOf(const gw::WireRequest& r) {
    std::vector<std::byte> b(sizeof(r));
    std::memcpy(b.data(), &r, sizeof(r));
    return b;
}
}  // namespace

TEST(Protocol, FrameSizesAreStable) {
    EXPECT_EQ(sizeof(gw::WireRequest), 48u);
    EXPECT_EQ(sizeof(gw::WireResponse), 32u);
}

TEST(Protocol, TranslatesToNewOrder) {
    const auto no = gw::toNewOrder(req(42, /*sell*/ 1, 12345, 7));
    EXPECT_EQ(static_cast<std::uint64_t>(no.id), 42u);
    EXPECT_EQ(no.side, exchange::core::Side::Sell);
    EXPECT_EQ(no.price.ticks(), 12345);
    EXPECT_EQ(no.qty.value(), 7u);
}

TEST(FrameAssembler, EmitsOneCompleteFrame) {
    gw::FrameAssembler<gw::WireRequest> fa;
    const auto b = bytesOf(req(1, 0, 100, 10));
    int count = 0;
    gw::WireRequest got{};
    fa.feed(b, [&](const gw::WireRequest& r) { ++count; got = r; });
    EXPECT_EQ(count, 1);
    EXPECT_EQ(got.orderId, 1u);
    EXPECT_EQ(fa.pending(), 0u);
}

TEST(FrameAssembler, EmitsMultipleFramesInOneFeed) {
    gw::FrameAssembler<gw::WireRequest> fa;
    std::vector<std::byte> two;
    for (auto id : {std::uint64_t{1}, std::uint64_t{2}}) {
        const auto b = bytesOf(req(id, 0, 100, 1));
        two.insert(two.end(), b.begin(), b.end());
    }
    std::vector<std::uint64_t> ids;
    fa.feed(two, [&](const gw::WireRequest& r) { ids.push_back(r.orderId); });
    ASSERT_EQ(ids.size(), 2u);
    EXPECT_EQ(ids[0], 1u);
    EXPECT_EQ(ids[1], 2u);
}

TEST(FrameAssembler, ReassemblesFrameSplitAcrossFeeds) {
    gw::FrameAssembler<gw::WireRequest> fa;
    const auto b = bytesOf(req(7, 0, 100, 5));
    int count = 0;
    // First half: no frame yet, bytes buffered.
    fa.feed(std::span<const std::byte>{b.data(), 20}, [&](const gw::WireRequest&) { ++count; });
    EXPECT_EQ(count, 0);
    EXPECT_EQ(fa.pending(), 20u);
    // Remaining bytes complete the frame.
    fa.feed(std::span<const std::byte>{b.data() + 20, b.size() - 20},
            [&](const gw::WireRequest& r) { ++count; EXPECT_EQ(r.orderId, 7u); });
    EXPECT_EQ(count, 1);
    EXPECT_EQ(fa.pending(), 0u);
}

TEST(FrameAssembler, HandlesByteAtATimeDelivery) {
    gw::FrameAssembler<gw::WireRequest> fa;
    const auto b = bytesOf(req(9, 1, 200, 3));
    int count = 0;
    for (std::size_t i = 0; i < b.size(); ++i) {
        fa.feed(std::span<const std::byte>{b.data() + i, 1},
                [&](const gw::WireRequest& r) { ++count; EXPECT_EQ(r.orderId, 9u); });
    }
    EXPECT_EQ(count, 1);
}

TEST(FrameAssembler, LeavesTrailingPartialBuffered) {
    gw::FrameAssembler<gw::WireRequest> fa;
    std::vector<std::byte> oneAndHalf;
    auto a = bytesOf(req(1, 0, 100, 1));
    auto b = bytesOf(req(2, 0, 100, 1));
    oneAndHalf.insert(oneAndHalf.end(), a.begin(), a.end());
    oneAndHalf.insert(oneAndHalf.end(), b.begin(), b.begin() + 10);  // half of 2nd
    int count = 0;
    fa.feed(oneAndHalf, [&](const gw::WireRequest&) { ++count; });
    EXPECT_EQ(count, 1);                 // only the complete one
    EXPECT_EQ(fa.pending(), 10u);        // half-frame held back
}
