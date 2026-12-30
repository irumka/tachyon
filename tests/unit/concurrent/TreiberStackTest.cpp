#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

#include "tachyon/concurrent/TreiberStack.hpp"
#include "tachyon/concurrent/TreiberStackNaive.hpp"

TEST(TreiberStackTest, LifoBasic) {
    TreiberStack<uint64_t> s;
    uint64_t out = 0;
    EXPECT_FALSE(s.pop(out));
    EXPECT_TRUE(s.push(10));
    EXPECT_TRUE(s.push(20));
    EXPECT_TRUE(s.push(30));
    EXPECT_TRUE(s.pop(out));
    EXPECT_EQ(out, 30U);
    EXPECT_TRUE(s.pop(out));
    EXPECT_EQ(out, 20U);
    EXPECT_TRUE(s.pop(out));
    EXPECT_EQ(out, 10U);
    EXPECT_FALSE(s.pop(out));
}

TEST(TreiberStackTest, ConcurrentNoLossNoDup) {
    constexpr int numThreads = 4;
    constexpr uint64_t perThread = 5000;
    TreiberStack<uint64_t> s;
    std::atomic<uint64_t> pushedSum{0};
    std::atomic<uint64_t> poppedSum{0};
    std::atomic<uint64_t> poppedCount{0};

    std::vector<std::thread> producers;
    for (int t = 0; t < numThreads; ++t) {
        producers.emplace_back([&, t] {
            uint64_t localSum = 0;
            uint64_t base = static_cast<uint64_t>(t) * perThread + 1;
            for (uint64_t i = 0; i < perThread; ++i) {
                uint64_t v = base + i;
                EXPECT_TRUE(s.push(v));
                localSum += v;
            }
            pushedSum.fetch_add(localSum, std::memory_order_relaxed);
        });
    }
    for (auto& th : producers) {
        th.join();
    }

    std::vector<std::thread> consumers;
    for (int t = 0; t < numThreads; ++t) {
        consumers.emplace_back([&] {
            uint64_t localSum = 0;
            uint64_t localCnt = 0;
            uint64_t out = 0;
            while (s.pop(out)) {
                localSum += out;
                ++localCnt;
            }
            poppedSum.fetch_add(localSum, std::memory_order_relaxed);
            poppedCount.fetch_add(localCnt, std::memory_order_relaxed);
        });
    }
    for (auto& th : consumers) {
        th.join();
    }

    EXPECT_EQ(poppedCount.load(), static_cast<uint64_t>(numThreads) * perThread);
    EXPECT_EQ(poppedSum.load(), pushedSum.load());
}

TEST(TreiberStackNaiveTest, SingleThreadBasic) {
    TreiberStackNaive s;
    size_t out = 0;
    EXPECT_FALSE(s.pop(out));
    EXPECT_TRUE(s.push(1));
    EXPECT_TRUE(s.push(2));
    EXPECT_TRUE(s.pop(out));
    EXPECT_EQ(out, 2U);
    EXPECT_TRUE(s.pop(out));
    EXPECT_EQ(out, 1U);
    EXPECT_FALSE(s.pop(out));
}
