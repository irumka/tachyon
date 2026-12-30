#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

#include "tachyon/concurrent/AtomicUtils.hpp"
#include "tachyon/core/TSC.hpp"

TEST(TSCTest, InvariantAndCalibration) {
    EXPECT_TRUE(InvariantTSC());
    double freq = calibrate(3);
    EXPECT_GT(freq, 0.5);
    EXPECT_LT(freq, 10.0);
    EXPECT_GT(frequencyGHz(), 0.5);

    uint64_t t0 = startMeasurement();
    uint64_t t1 = finishMeasurement();
    EXPECT_GE(t1, t0);
    EXPECT_GE(ticksToNanoseconds(1000000), 100000U);
}

TEST(AtomicUtilsTest, CoreAndBarrier) {
    EXPECT_GE(availableCores(), 1U);
    EXPECT_GE(currentCore(), 0);
    EXPECT_TRUE(pinThreadToCore(0));

    CacheAligned<uint64_t, 64> aligned(std::in_place, 77U);
    EXPECT_EQ(reinterpret_cast<uintptr_t>(&aligned) % 64U, 0U);
    EXPECT_EQ(aligned.getValue(), 77U);

    constexpr int numThreads = 4;
    SmartBarrier barrier(numThreads);
    std::atomic<int> phase1{0};
    std::atomic<int> phase2{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < numThreads; ++i) {
        threads.emplace_back([&] {
            phase1.fetch_add(1, std::memory_order_relaxed);
            barrier.arriveAndWait();
            EXPECT_EQ(phase1.load(std::memory_order_acquire), numThreads);
            phase2.fetch_add(1, std::memory_order_relaxed);
            barrier.arriveAndWait();
            EXPECT_EQ(phase2.load(std::memory_order_acquire), numThreads);
        });
    }
    for (auto& th : threads) {
        th.join();
    }
}
