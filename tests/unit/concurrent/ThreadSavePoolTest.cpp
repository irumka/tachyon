#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

#include "tachyon/concurrent/SPSCRingBuffer.hpp"
#include "tachyon/concurrent/ThreadSavePool.hpp"

TEST(ThreadSavePoolTest, AllSizeClassesAndHuge) {
    ThreadSavePool pool;
    std::vector<void*> ptrs;
    ptrs.reserve(NUM_SIZE_CLASSES + 2);

    for (size_t i = 0; i < NUM_SIZE_CLASSES; ++i) {
        uint32_t sz = SIZE_CLASSES[i];
        void* p = pool.allocate(sz);
        ASSERT_NE(p, nullptr) << "class=" << i << " size=" << sz;
        std::memset(p, static_cast<int>(i + 1), sz);
        uintptr_t segAddr = reinterpret_cast<uintptr_t>(p) & ~(static_cast<uintptr_t>(HUGE_PAGE_SIZE) - 1);
        EXPECT_EQ(segAddr % HUGE_PAGE_SIZE, 0U);
        ptrs.push_back(p);
    }

    void* huge1 = pool.allocate(600'000);
    ASSERT_NE(huge1, nullptr);
    std::memset(huge1, 0xAB, 600'000);
    ptrs.push_back(huge1);

    void* huge2 = pool.allocate(3'000'000);
    ASSERT_NE(huge2, nullptr);
    std::memset(huge2, 0xCD, 3'000'000);
    ptrs.push_back(huge2);

    for (void* p : ptrs) {
        pool.deallocate(p);
    }
}

TEST(ThreadSavePoolTest, ProducerConsumerRemoteFree) {
    ThreadSavePool pool;
    SPSCRingBuffer<void*> q(4096);
    constexpr size_t total = 200'000;

    std::thread producer([&] {
        for (size_t i = 0; i < total; ++i) {
            void* p = pool.allocate(64);
            ASSERT_NE(p, nullptr);
            *static_cast<uint64_t*>(p) = i;
            while (!q.tryPush(p)) {
                cpuPause();
            }
        }
    });

    std::thread consumer([&] {
        void* p = nullptr;
        for (size_t i = 0; i < total; ++i) {
            while (!q.tryPop(p)) {
                cpuPause();
            }
            EXPECT_EQ(*static_cast<uint64_t*>(p), i);
            pool.deallocate(p);
        }
    });

    producer.join();
    consumer.join();
}

TEST(ThreadSavePoolTest, AbandonedAdoption) {
    ThreadSavePool pool;
    std::vector<void*> leakedFromDeadThread;
    leakedFromDeadThread.reserve(512);

    std::thread creator([&] {
        for (size_t i = 0; i < 512; ++i) {
            void* p = pool.allocate(64);
            ASSERT_NE(p, nullptr);
            *static_cast<uint64_t*>(p) = i;
            leakedFromDeadThread.push_back(p);
        }
    });
    creator.join();

    std::thread adopter([&] {
        std::vector<void*> fresh;
        for (size_t i = 0; i < 128; ++i) {
            void* p = pool.allocate(64);
            ASSERT_NE(p, nullptr);
            fresh.push_back(p);
        }
        for (void* p : leakedFromDeadThread) {
            pool.deallocate(p);
        }
        for (void* p : fresh) {
            pool.deallocate(p);
        }
    });
    adopter.join();
}
