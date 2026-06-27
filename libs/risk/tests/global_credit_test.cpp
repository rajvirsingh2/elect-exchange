#include "exchange/risk/global_credit.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

namespace r = exchange::risk;

TEST(GlobalCredit, ReserveReleaseRespectsLimit) {
    r::GlobalCreditRisk<8> risk;
    risk.registerAccount(1, /*limit=*/1000);

    EXPECT_TRUE(risk.reserve(1, 600));
    EXPECT_EQ(risk.used(1), 600);
    EXPECT_FALSE(risk.reserve(1, 500));    // 1100 > 1000 -> reject, no change
    EXPECT_EQ(risk.used(1), 600);
    EXPECT_TRUE(risk.reserve(1, 400));     // exactly at limit
    EXPECT_EQ(risk.used(1), 1000);

    risk.release(1, 600);
    EXPECT_EQ(risk.used(1), 400);
    EXPECT_TRUE(risk.reserve(1, 500));     // headroom freed
    EXPECT_EQ(risk.used(1), 900);
}

TEST(GlobalCredit, UnknownClientRejected) {
    r::GlobalCreditRisk<8> risk;
    EXPECT_FALSE(risk.reserve(3, 1));
    EXPECT_FALSE(risk.known(3));
}

// Many threads hammer one account; the limit must never be exceeded, and the
// number of successful unit reservations equals the limit exactly.
TEST(GlobalCredit, ConcurrentReservesNeverExceedLimit) {
    constexpr std::int64_t kLimit = 10'000;
    r::GlobalCreditRisk<8> risk;
    risk.registerAccount(1, kLimit);

    std::atomic<std::int64_t> ok{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&] {
            for (int i = 0; i < 5'000; ++i) {
                if (risk.reserve(1, 1)) ok.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (auto& th : threads) th.join();

    EXPECT_EQ(ok.load(), kLimit);          // exactly limit succeeded
    EXPECT_EQ(risk.used(1), kLimit);       // and accounting agrees
    EXPECT_FALSE(risk.reserve(1, 1));      // full
}
