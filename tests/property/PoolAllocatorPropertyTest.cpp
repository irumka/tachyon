#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

#include "tachyon/memory/PoolAllocator.hpp"

namespace {

constexpr size_t frameSize = 64;
constexpr size_t wordsPerBlock = frameSize / sizeof(std::uint64_t);

struct LiveBlock {
    void* ptr = nullptr;
    std::uint64_t tag = 0;
};

void writeBlock(void* ptr, std::uint64_t tag) {
    auto* bytes = static_cast<std::byte*>(ptr);
    for (size_t w = 0; w < wordsPerBlock; w++) {
        std::uint64_t val = tag * 100 + static_cast<std::uint64_t>(w);
        std::memcpy(bytes + w * sizeof(std::uint64_t), &val, sizeof(val));
    }
}

void verifyBlock(const void* ptr, std::uint64_t tag) {
    const auto* bytes = static_cast<const std::byte*>(ptr);
    for (size_t w = 0; w < wordsPerBlock; w++) {
        std::uint64_t expected = tag * 100 + static_cast<std::uint64_t>(w);
        std::uint64_t actual = 0;
        std::memcpy(&actual, bytes + w * sizeof(std::uint64_t), sizeof(actual));
        ASSERT_EQ(actual, expected);
    }
}

}

TEST(PoolAllocatorPropertyTest, HalfMillionRandomAllocationsPreserveBlockIntegrity) {
    size_t cap = 512;
    size_t iterations = 500000;

    PoolAllocator pool(frameSize, cap, frameSize);
    ASSERT_TRUE(pool.isValid());

    std::vector<LiveBlock> live;
    live.reserve(cap);

    std::mt19937_64 rng(123456789);
    std::uniform_int_distribution<int> actionDist(0, 1);
    std::uint64_t nextTag = 1;

    for (size_t i = 0; i < iterations; i++) {
        bool doAlloc = live.empty() || (actionDist(rng) == 0);

        if (doAlloc) {
            void* ptr = pool.allocate();
            if (live.size() == cap) {
                ASSERT_EQ(ptr, nullptr);
            } else {
                ASSERT_NE(ptr, nullptr);
                ASSERT_TRUE(pool.owns(ptr));
                ASSERT_EQ(reinterpret_cast<std::uintptr_t>(ptr) % frameSize, size_t{0});

                std::uint64_t tag = nextTag++;
                writeBlock(ptr, tag);
                live.push_back(LiveBlock{ptr, tag});
            }
        } else {
            std::uniform_int_distribution<size_t> idxDist(0, live.size() - 1);
            size_t idx = idxDist(rng);
            verifyBlock(live[idx].ptr, live[idx].tag);
            pool.deallocate(live[idx].ptr);
            live[idx] = live.back();
            live.pop_back();
        }

        ASSERT_EQ(pool.getUsed(), live.size());
        ASSERT_EQ(pool.getFree(), cap - live.size());

        if ((i + 1) % 10000 == 0) {
            for (const auto& block : live) {
                verifyBlock(block.ptr, block.tag);
            }
        }
    }

    for (const auto& block : live) {
        verifyBlock(block.ptr, block.tag);
        pool.deallocate(block.ptr);
    }

    EXPECT_EQ(pool.getUsed(), size_t{0});
    EXPECT_EQ(pool.getFree(), cap);
}