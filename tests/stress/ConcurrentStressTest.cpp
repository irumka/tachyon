#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

#include "tachyon/concurrent/AtomicUtils.hpp"
#include "tachyon/concurrent/FAAQueue.hpp"
#include "tachyon/concurrent/MPMCRingBuffer.hpp"
#include "tachyon/concurrent/MSQueue.hpp"
#include "tachyon/concurrent/ThreadSavePool.hpp"

namespace {

template <size_t Bytes>
struct Payload {
    uint64_t id = 0;
    std::array<uint8_t, Bytes - sizeof(uint64_t)> pad{};
};

template <>
struct Payload<8> {
    uint64_t id = 0;
};

template <typename Queue, typename PayloadT, typename PushFn, typename PopFn>
void runQueueMatrixCase(int producers, int consumers, uint64_t perProducer, Queue& q, PushFn pushFn, PopFn popFn) {
    const uint64_t total = static_cast<uint64_t>(producers) * perProducer;
    std::atomic<uint64_t> consumed{0};
    std::atomic<uint64_t> sumPop{0};
    std::atomic<uint64_t> xorPop{0};

    uint64_t expectedSum = 0;
    uint64_t expectedXor = 0;
    for (uint64_t i = 1; i <= total; ++i) {
        expectedSum += i;
        expectedXor ^= i;
    }

    SmartBarrier barrier(producers + consumers);
    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(producers + consumers));

    for (int p = 0; p < producers; ++p) {
        threads.emplace_back([&, p] {
            barrier.arriveAndWait();
            uint64_t base = static_cast<uint64_t>(p) * perProducer + 1;
            for (uint64_t i = 0; i < perProducer; ++i) {
                PayloadT item{};
                item.id = base + i;
                while (!pushFn(q, item)) {
                    cpuPause();
                }
            }
        });
    }

    for (int c = 0; c < consumers; ++c) {
        threads.emplace_back([&] {
            barrier.arriveAndWait();
            uint64_t localSum = 0;
            uint64_t localXor = 0;
            PayloadT out{};
            while (consumed.load(std::memory_order_relaxed) < total) {
                if (popFn(q, out)) {
                    localSum += out.id;
                    localXor ^= out.id;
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

template <size_t Bytes>
void testMpmcAllConfigs(uint64_t perProducer) {
    struct Config {
        int p;
        int c;
    };
    const std::array<Config, 6> configs{{
        {1, 1},
        {1, 4},
        {4, 1},
        {4, 4},
        {8, 8},
        {12, 12},
    }};
    for (const auto& cfg : configs) {
        MPMCRingBuffer<Payload<Bytes>> q(1024);
        runQueueMatrixCase<MPMCRingBuffer<Payload<Bytes>>, Payload<Bytes>>(
            cfg.p,
            cfg.c,
            perProducer,
            q,
            [](auto& queue, const auto& item) { return queue.tryPush(item); },
            [](auto& queue, auto& out) { return queue.tryPop(out); });
    }
}

template <size_t Bytes>
void testMsQueueAllConfigs(uint64_t perProducer) {
    struct Config {
        int p;
        int c;
    };
    const std::array<Config, 5> configs{{
        {1, 1},
        {1, 4},
        {4, 1},
        {4, 4},
        {8, 8},
    }};
    for (const auto& cfg : configs) {
        MSQueue<Payload<Bytes>> q;
        runQueueMatrixCase<MSQueue<Payload<Bytes>>, Payload<Bytes>>(
            cfg.p,
            cfg.c,
            perProducer,
            q,
            [](auto& queue, const auto& item) { return queue.push(item); },
            [](auto& queue, auto& out) { return queue.pop(out); });
    }
}

template <size_t Bytes>
void testFaaQueueAllConfigs(uint64_t perProducer) {
    struct Config {
        int p;
        int c;
    };
    const std::array<Config, 5> configs{{
        {1, 1},
        {1, 4},
        {4, 1},
        {4, 4},
        {8, 8},
    }};
    for (const auto& cfg : configs) {
        FAAQueue<Payload<Bytes>, 64> q;
        runQueueMatrixCase<FAAQueue<Payload<Bytes>, 64>, Payload<Bytes>>(
            cfg.p,
            cfg.c,
            perProducer,
            q,
            [](auto& queue, const auto& item) { return queue.enqueue(item); },
            [](auto& queue, auto& out) { return queue.dequeue(out); });
    }
}

}

TEST(ConcurrentStressTest, MpmcMatrix8B) {
    testMpmcAllConfigs<8>(2000);
}

TEST(ConcurrentStressTest, MpmcMatrix64B) {
    testMpmcAllConfigs<64>(2000);
}

TEST(ConcurrentStressTest, MpmcMatrix256B) {
    testMpmcAllConfigs<256>(1000);
}

TEST(ConcurrentStressTest, MsQueueMatrix8B) {
    testMsQueueAllConfigs<8>(2000);
}

TEST(ConcurrentStressTest, MsQueueMatrix64B) {
    testMsQueueAllConfigs<64>(1000);
}

TEST(ConcurrentStressTest, FaaQueueMatrix8B) {
    testFaaQueueAllConfigs<8>(2000);
}

TEST(ConcurrentStressTest, FaaQueueMatrix64B) {
    testFaaQueueAllConfigs<64>(1000);
}

TEST(ConcurrentStressTest, ThreadSavePoolChurnWaves) {
    ThreadSavePool pool;
    constexpr int waves = 100;
    constexpr int threadsPerWave = 8;

    for (int w = 0; w < waves; ++w) {
        std::vector<std::vector<void*>> handoff(static_cast<size_t>(threadsPerWave));
        std::vector<std::thread> threads;
        threads.reserve(static_cast<size_t>(threadsPerWave));

        for (int t = 0; t < threadsPerWave; ++t) {
            threads.emplace_back([&, t] {
                auto& out = handoff[static_cast<size_t>(t)];
                out.reserve(32);
                for (int i = 0; i < 64; ++i) {
                    size_t sz = SIZE_CLASSES[static_cast<size_t>((t * 7 + i) % 16)];
                    void* p = pool.allocate(sz);
                    ASSERT_NE(p, nullptr);
                    *static_cast<uint64_t*>(p) = static_cast<uint64_t>(t * 1000 + i);
                    if (i % 2 == 0) {
                        pool.deallocate(p);
                    } else {
                        out.push_back(p);
                    }
                }
            });
        }
        for (auto& th : threads) {
            th.join();
        }

        std::thread cleaner([&] {
            for (auto& vec : handoff) {
                for (void* p : vec) {
                    pool.deallocate(p);
                }
            }
        });
        cleaner.join();
    }
}
