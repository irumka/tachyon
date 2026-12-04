#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <unordered_set>
#include <utility>
#include <vector>

#include "tachyon/memory/PoolAllocator.hpp"

TEST(PoolAllocatorTest, InvalidParametersProduceInvalidPool) {
    PoolAllocator zeroCap(64, 0);
    EXPECT_FALSE(zeroCap.isValid());
    EXPECT_EQ(zeroCap.allocate(), nullptr);

    PoolAllocator zeroFrame(0, 16);
    EXPECT_FALSE(zeroFrame.isValid());
    EXPECT_EQ(zeroFrame.allocate(), nullptr);

    PoolAllocator overflowAlign(std::numeric_limits<size_t>::max(), 4, 64);
    EXPECT_FALSE(overflowAlign.isValid());
    EXPECT_EQ(overflowAlign.allocate(), nullptr);

    PoolAllocator overflowTotal(1024, std::numeric_limits<size_t>::max(), 64);
    EXPECT_FALSE(overflowTotal.isValid());
    EXPECT_EQ(overflowTotal.allocate(), nullptr);
}

TEST(PoolAllocatorTest, NonPowerOfTwoAlignmentRoundsUpAndAlignsPointers) {
    size_t cap = 32;
    PoolAllocator pool(20, cap, 24);
    ASSERT_TRUE(pool.isValid());
    EXPECT_EQ(pool.getFrameSize(), size_t{32});

    for (size_t i = 0; i < cap; i++) {
        void* ptr = pool.allocate();
        ASSERT_NE(ptr, nullptr);
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(ptr) % 32, size_t{0});
    }

    PoolAllocator smallAlign(5, 16, 3);
    ASSERT_TRUE(smallAlign.isValid());
    EXPECT_EQ(smallAlign.getFrameSize(), size_t{8});
    for (size_t i = 0; i < 16; i++) {
        void* ptr = smallAlign.allocate();
        ASSERT_NE(ptr, nullptr);
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(ptr) % 8, size_t{0});
    }
}

TEST(PoolAllocatorTest, ExhaustionAndReuseAfterDeallocate) {
    size_t cap = 8;
    PoolAllocator pool(64, cap, 64);
    ASSERT_TRUE(pool.isValid());

    std::vector<void*> ptrs;
    std::unordered_set<void*> uniquePtrs;
    for (size_t i = 0; i < cap; i++) {
        void* ptr = pool.allocate();
        ASSERT_NE(ptr, nullptr);
        ptrs.push_back(ptr);
        uniquePtrs.insert(ptr);
    }
    EXPECT_EQ(uniquePtrs.size(), cap);
    EXPECT_EQ(pool.allocate(), nullptr);

    pool.deallocate(ptrs[2]);
    pool.deallocate(ptrs[5]);

    void* reused1 = pool.allocate();
    void* reused2 = pool.allocate();
    ASSERT_NE(reused1, nullptr);
    ASSERT_NE(reused2, nullptr);
    EXPECT_NE(reused1, reused2);
    EXPECT_EQ(pool.allocate(), nullptr);
}

TEST(PoolAllocatorTest, DeallocateIgnoresNullAndForeignPointers) {
    PoolAllocator pool(64, 4, 64);
    ASSERT_TRUE(pool.isValid());

    void* p1 = pool.allocate();
    void* p2 = pool.allocate();
    ASSERT_NE(p1, nullptr);
    ASSERT_NE(p2, nullptr);
    EXPECT_EQ(pool.getUsed(), size_t{2});
    EXPECT_EQ(pool.getFree(), size_t{2});

    std::uint64_t stackVar = 42;
    auto heapVar = std::make_unique<std::uint64_t>(99);

    EXPECT_FALSE(pool.owns(nullptr));
    EXPECT_FALSE(pool.owns(&stackVar));
    EXPECT_FALSE(pool.owns(heapVar.get()));

    pool.deallocate(nullptr);
    pool.deallocate(&stackVar);
    pool.deallocate(heapVar.get());

    EXPECT_EQ(pool.getUsed(), size_t{2});
    EXPECT_EQ(pool.getFree(), size_t{2});
}

TEST(PoolAllocatorTest, GettersAndOwnsTrackPoolState) {
    size_t cap = 4;
    PoolAllocator pool(32, cap, 32);
    ASSERT_TRUE(pool.isValid());
    EXPECT_EQ(pool.getCap(), cap);
    EXPECT_EQ(pool.getFree(), cap);
    EXPECT_EQ(pool.getUsed(), size_t{0});

    std::vector<void*> ptrs;
    for (size_t i = 0; i < cap; i++) {
        void* ptr = pool.allocate();
        ASSERT_NE(ptr, nullptr);
        EXPECT_TRUE(pool.owns(ptr));
        ptrs.push_back(ptr);
        EXPECT_EQ(pool.getUsed(), i + 1);
        EXPECT_EQ(pool.getFree(), cap - (i + 1));
    }

    for (size_t i = 0; i < cap; i++) {
        pool.deallocate(ptrs[i]);
        EXPECT_EQ(pool.getUsed(), cap - (i + 1));
        EXPECT_EQ(pool.getFree(), i + 1);
    }
}

TEST(PoolAllocatorTest, MoveConstructorTransfersPool) {
    PoolAllocator src(64, 4, 64);
    ASSERT_TRUE(src.isValid());

    void* p1 = src.allocate();
    void* p2 = src.allocate();
    ASSERT_NE(p1, nullptr);
    ASSERT_NE(p2, nullptr);
    std::memset(p1, 33, 64);
    std::memset(p2, 77, 64);

    PoolAllocator dst(std::move(src));
    EXPECT_FALSE(src.isValid());
    EXPECT_EQ(src.getCap(), size_t{0});
    EXPECT_EQ(src.getFree(), size_t{0});
    EXPECT_EQ(src.allocate(), nullptr);

    ASSERT_TRUE(dst.isValid());
    EXPECT_EQ(dst.getCap(), size_t{4});
    EXPECT_EQ(dst.getUsed(), size_t{2});
    EXPECT_EQ(dst.getFree(), size_t{2});
    EXPECT_TRUE(dst.owns(p1));
    EXPECT_TRUE(dst.owns(p2));
    EXPECT_EQ(static_cast<std::byte*>(p1)[0], std::byte{33});
    EXPECT_EQ(static_cast<std::byte*>(p2)[63], std::byte{77});

    dst.deallocate(p1);
    dst.deallocate(p2);
    EXPECT_EQ(dst.getFree(), size_t{4});
}

TEST(PoolAllocatorTest, MoveAssignmentAndSelfAssignment) {
    PoolAllocator dst(32, 2, 32);
    PoolAllocator src(64, 4, 64);
    ASSERT_TRUE(dst.isValid());
    ASSERT_TRUE(src.isValid());

    void* p = src.allocate();
    ASSERT_NE(p, nullptr);
    std::memset(p, 58, 64);

    dst = std::move(src);
    EXPECT_FALSE(src.isValid());
    EXPECT_EQ(src.getCap(), size_t{0});
    EXPECT_EQ(src.allocate(), nullptr);

    ASSERT_TRUE(dst.isValid());
    EXPECT_EQ(dst.getCap(), size_t{4});
    EXPECT_EQ(dst.getUsed(), size_t{1});
    EXPECT_TRUE(dst.owns(p));
    EXPECT_EQ(static_cast<std::byte*>(p)[0], std::byte{58});

    PoolAllocator* self = &dst;
    dst = std::move(*self);
    ASSERT_TRUE(dst.isValid());
    EXPECT_EQ(dst.getCap(), size_t{4});
    EXPECT_EQ(dst.getUsed(), size_t{1});
    EXPECT_TRUE(dst.owns(p));

    dst.deallocate(p);
    EXPECT_EQ(dst.getFree(), size_t{4});
}

TEST(PoolAllocatorTest, AllocatedBlocksDoNotOverlap) {
    size_t frameSize = 64;
    size_t cap = 16;
    PoolAllocator pool(frameSize, cap, 64);
    ASSERT_TRUE(pool.isValid());

    std::vector<std::byte*> blocks;
    for (size_t i = 0; i < cap; i++) {
        auto* ptr = static_cast<std::byte*>(pool.allocate());
        ASSERT_NE(ptr, nullptr);
        std::memset(ptr, static_cast<int>(i + 1), frameSize);
        blocks.push_back(ptr);
    }

    for (size_t i = 0; i < cap; i++) {
        auto expected = static_cast<std::byte>(i + 1);
        for (size_t b = 0; b < frameSize; b++) {
            EXPECT_EQ(blocks[i][b], expected);
        }
    }
}