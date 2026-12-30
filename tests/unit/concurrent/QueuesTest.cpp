#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

#include "tachyon/concurrent/AtomicUtils.hpp"
#include "tachyon/concurrent/FAAQueue.hpp"
#include "tachyon/concurrent/MPMCRingBuffer.hpp"
#include "tachyon/concurrent/MSQueue.hpp"

TEST(QueuesTest, MsQueueFifoAndConcurrent) {
    MSQueue<uint64_t> q;
    uint64_t out = 0;
    EXPECT_FALSE(q.pop(out));
    for (uint64_t i = 1; i <= 10; ++i) {
        EXPECT_TRUE(q.push(i));
    }
    for (uint64_t i = 1; i <= 10; ++i) {
        EXPECT_TRUE(q.pop(out));
        EXPECT_EQ(out, i);
    }
    EXPECT_FALSE(q.pop(out));

    constexpr int producers = 4;
    constexpr int consumers = 4;
    constexpr uint64_t perProducer = 5000;
    constexpr uint64_t total = static_cast<uint64_t>(producers) * perProducer;
    std::atomic<uint64_t> consumed{0};
    std::atomic<uint64_t> sumPop{0};
    std::atomic<uint64_t> xorPop{0};
    uint64_t expectedSum = 0;
    uint64_t expectedXor = 0;
    for (uint64_t i = 1; i <= total; ++i) {
        expectedSum += i;
        expectedXor ^= i;
    }

    std::vector<std::thread> threads;
    for (int p = 0; p < producers; ++p) {
        threads.emplace_back([&, p] {
            uint64_t base = static_cast<uint64_t>(p) * perProducer + 1;
            for (uint64_t i = 0; i < perProducer; ++i) {
                EXPECT_TRUE(q.push(base + i));
            }
        });
    }
    for (int c = 0; c < consumers; ++c) {
        threads.emplace_back([&] {
            uint64_t localSum = 0;
            uint64_t localXor = 0;
            uint64_t v = 0;
            while (consumed.load(std::memory_order_relaxed) < total) {
                if (q.pop(v)) {
                    localSum += v;
                    localXor ^= v;
                    consumed.fetch_add(1, std::memory_order_relaxed);
                } else {
                    cpuPause();
                }
            }
            sumPop.fetch_add(localSum, std::memory_order_relaxed);
            xorPop.fetch_xor(localXor, std::memory_order_relaxed);
        });
    }
    for (auto& th : threads) {
        th.join();
    }

    EXPECT_EQ(consumed.load(), total);
    EXPECT_EQ(sumPop.load(), expectedSum);
    EXPECT_EQ(xorPop.load(), expectedXor);
}

TEST(QueuesTest, MpmcRingBufferFifoAndFull) {
    MPMCRingBuffer<uint64_t> q(8);
    uint64_t out = 0;
    EXPECT_FALSE(q.tryPop(out));
    for (uint64_t i = 1; i <= 8; ++i) {
        EXPECT_TRUE(q.tryPush(i));
    }
    EXPECT_FALSE(q.tryPush(9));
    for (uint64_t i = 1; i <= 8; ++i) {
        EXPECT_TRUE(q.tryPop(out));
        EXPECT_EQ(out, i);
    }
    EXPECT_FALSE(q.tryPop(out));
}

TEST(QueuesTest, FaaQueueFifoAndConcurrent) {
    FAAQueue<uint64_t, 64> q;
    uint64_t out = 0;
    EXPECT_FALSE(q.dequeue(out));
    for (uint64_t i = 1; i <= 200; ++i) {
        EXPECT_TRUE(q.enqueue(i));
    }
    for (uint64_t i = 1; i <= 200; ++i) {
        EXPECT_TRUE(q.dequeue(out));
        EXPECT_EQ(out, i);
    }
    EXPECT_FALSE(q.dequeue(out));

    constexpr int producers = 4;
    constexpr int consumers = 4;
    constexpr uint64_t perProducer = 5000;
    constexpr uint64_t total = static_cast<uint64_t>(producers) * perProducer;
    std::atomic<uint64_t> consumed{0};
    std::atomic<uint64_t> sumPop{0};
    std::atomic<uint64_t> xorPop{0};
    uint64_t expectedSum = 0;
    uint64_t expectedXor = 0;
    for (uint64_t i = 1; i <= total; ++i) {
        expectedSum += i;
        expectedXor ^= i;
    }

    std::vector<std::thread> threads;
    for (int p = 0; p < producers; ++p) {
        threads.emplace_back([&, p] {
            uint64_t base = static_cast<uint64_t>(p) * perProducer + 1;
            for (uint64_t i = 0; i < perProducer; ++i) {
                EXPECT_TRUE(q.enqueue(base + i));
            }
        });
    }
    for (int c = 0; c < consumers; ++c) {
        threads.emplace_back([&] {
            uint64_t localSum = 0;
            uint64_t localXor = 0;
            uint64_t v = 0;
            while (consumed.load(std::memory_order_relaxed) < total) {
                if (q.dequeue(v)) {
                    localSum += v;
                    localXor ^= v;
                    consumed.fetch_add(1, std::memory_order_relaxed);
                } else {
                    cpuPause();
                }
            }
            sumPop.fetch_add(localSum, std::memory_order_relaxed);
            xorPop.fetch_xor(localXor, std::memory_order_relaxed);
        });
    }
    for (auto& th : threads) {
        th.join();
    }

    EXPECT_EQ(consumed.load(), total);
    EXPECT_EQ(sumPop.load(), expectedSum);
    EXPECT_EQ(xorPop.load(), expectedXor);
}
