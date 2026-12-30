#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <thread>
#include <vector>

#include "tachyon/concurrent/SPSCRingBuffer.hpp"

TEST(SPSCRingBufferTest, BoundsAndWrapAround) {
    SPSCRingBuffer<uint64_t> q(4);
    uint64_t out = 0;
    EXPECT_FALSE(q.tryPop(out));

    for (uint64_t i = 0; i < 4; ++i) {
        EXPECT_TRUE(q.tryPush(i + 1));
    }
    EXPECT_FALSE(q.tryPush(99));

    for (uint64_t round = 0; round < 20; ++round) {
        for (uint64_t i = 0; i < 4; ++i) {
            EXPECT_TRUE(q.tryPop(out));
            EXPECT_EQ(out, round * 4 + i + 1);
        }
        EXPECT_FALSE(q.tryPop(out));
        for (uint64_t i = 0; i < 4; ++i) {
            EXPECT_TRUE(q.tryPush((round + 1) * 4 + i + 1));
        }
    }
}

TEST(SPSCRingBufferTest, BatchApi) {
    SPSCRingBuffer<uint64_t> q(8);
    std::array<uint64_t, 10> in{1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    std::array<uint64_t, 10> out{};

    EXPECT_EQ(q.tryPushBatch(in.data(), in.size()), 8U);
    EXPECT_EQ(q.tryPopBatch(out.data(), 5), 5U);
    for (size_t i = 0; i < 5; ++i) {
        EXPECT_EQ(out[i], in[i]);
    }
    EXPECT_EQ(q.tryPushBatch(in.data() + 8, 2), 2U);
    size_t got = q.tryPopBatch(out.data(), 10);
    got += q.tryPopBatch(out.data() + got, 10 - got);
    EXPECT_EQ(got, 5U);
    EXPECT_EQ(out[0], 6U);
    EXPECT_EQ(out[4], 10U);
}

TEST(SPSCRingBufferTest, ConcurrentFifo) {
    constexpr uint64_t count = 200'000;
    SPSCRingBuffer<uint64_t> q(1024);

    std::thread producer([&] {
        for (uint64_t i = 1; i <= count; ++i) {
            while (!q.tryPush(i)) {
                cpuPause();
            }
        }
    });

    std::thread consumer([&] {
        uint64_t val = 0;
        for (uint64_t i = 1; i <= count; ++i) {
            while (!q.tryPop(val)) {
                cpuPause();
            }
            EXPECT_EQ(val, i);
        }
    });

    producer.join();
    consumer.join();
}
