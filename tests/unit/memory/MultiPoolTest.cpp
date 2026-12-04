#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>

#include "tachyon/memory/MultiPool.hpp"

TEST(MultiPoolTest, InvalidParametersProduceEmptyMultiPool) {
    MultiPool zeroCap(4, 0);
    EXPECT_EQ(zeroCap.getMaxFrameSize(), size_t{0});
    EXPECT_EQ(zeroCap.allocate(16), nullptr);

    MultiPool zeroCount(0, 8);
    EXPECT_EQ(zeroCount.getMaxFrameSize(), size_t{0});
    EXPECT_EQ(zeroCount.allocate(16), nullptr);

    MultiPool bothZero(0, 0);
    EXPECT_EQ(bothZero.getMaxFrameSize(), size_t{0});
    EXPECT_EQ(bothZero.allocate(1), nullptr);
}

TEST(MultiPoolTest, SmallSizesUseFirstPool) {
    MultiPool mp(4, 4);
    void* p1 = mp.allocate(1);
    void* p4 = mp.allocate(4);
    void* p8 = mp.allocate(8);
    void* p16 = mp.allocate(16);

    ASSERT_NE(p1, nullptr);
    ASSERT_NE(p4, nullptr);
    ASSERT_NE(p8, nullptr);
    ASSERT_NE(p16, nullptr);

    EXPECT_EQ(mp.allocate(1), nullptr);
    EXPECT_EQ(mp.allocate(16), nullptr);

    void* p17 = mp.allocate(17);
    ASSERT_NE(p17, nullptr);

    mp.deallocate(p1);
    mp.deallocate(p4);
    mp.deallocate(p8);
    mp.deallocate(p16);
    mp.deallocate(p17);
}

TEST(MultiPoolTest, IntermediateSizesRouteToExpectedPools) {
    MultiPool mp(8, 2);

    void* a1 = mp.allocate(17);
    void* a2 = mp.allocate(32);
    ASSERT_NE(a1, nullptr);
    ASSERT_NE(a2, nullptr);
    EXPECT_EQ(mp.allocate(20), nullptr);

    void* b1 = mp.allocate(100);
    void* b2 = mp.allocate(128);
    ASSERT_NE(b1, nullptr);
    ASSERT_NE(b2, nullptr);
    EXPECT_EQ(mp.allocate(65), nullptr);

    void* c1 = mp.allocate(1000);
    void* c2 = mp.allocate(1024);
    ASSERT_NE(c1, nullptr);
    ASSERT_NE(c2, nullptr);
    EXPECT_EQ(mp.allocate(513), nullptr);

    std::memset(a1, 11, 17);
    std::memset(b1, 22, 100);
    std::memset(c1, 33, 1000);

    EXPECT_EQ(static_cast<std::byte*>(a1)[16], std::byte{11});
    EXPECT_EQ(static_cast<std::byte*>(b1)[99], std::byte{22});
    EXPECT_EQ(static_cast<std::byte*>(c1)[999], std::byte{33});

    mp.deallocate(a1);
    mp.deallocate(a2);
    mp.deallocate(b1);
    mp.deallocate(b2);
    mp.deallocate(c1);
    mp.deallocate(c2);
}

TEST(MultiPoolTest, MaxFrameSizeBoundaryAndExceedingReturnsNullptr) {
    MultiPool mp(6, 2);
    EXPECT_EQ(mp.getMaxFrameSize(), size_t{512});
    EXPECT_EQ(mp.allocate(0), nullptr);

    void* maxPtr = mp.allocate(512);
    ASSERT_NE(maxPtr, nullptr);
    std::memset(maxPtr, 74, 512);
    EXPECT_EQ(static_cast<std::byte*>(maxPtr)[0], std::byte{74});
    EXPECT_EQ(static_cast<std::byte*>(maxPtr)[511], std::byte{74});

    EXPECT_EQ(mp.allocate(513), nullptr);
    EXPECT_EQ(mp.allocate(1024), nullptr);

    mp.deallocate(maxPtr);
}

TEST(MultiPoolTest, DeallocateReusesSlotInSameSizeClass) {
    MultiPool mp(4, 2);
    void* p1 = mp.allocate(64);
    void* p2 = mp.allocate(64);
    ASSERT_NE(p1, nullptr);
    ASSERT_NE(p2, nullptr);
    EXPECT_EQ(mp.allocate(64), nullptr);

    mp.deallocate(nullptr);
    mp.deallocate(p1);

    void* p3 = mp.allocate(50);
    ASSERT_NE(p3, nullptr);
    EXPECT_EQ(p3, p1);
    EXPECT_EQ(mp.allocate(64), nullptr);

    mp.deallocate(p2);
    mp.deallocate(p3);
}

TEST(MultiPoolTest, MoveConstructorTransfersOwnership) {
    MultiPool src(4, 2);
    void* p = src.allocate(32);
    ASSERT_NE(p, nullptr);
    std::memset(p, 49, 32);

    MultiPool dst(std::move(src));
    EXPECT_EQ(src.getCap(), size_t{0});
    EXPECT_EQ(src.getAllocCount(), size_t{0});
    EXPECT_EQ(src.getMaxFrameSize(), size_t{0});
    EXPECT_EQ(src.allocate(16), nullptr);

    EXPECT_EQ(dst.getCap(), size_t{2});
    EXPECT_EQ(dst.getAllocCount(), size_t{4});
    EXPECT_EQ(dst.getMaxFrameSize(), size_t{128});
    EXPECT_EQ(static_cast<std::byte*>(p)[31], std::byte{49});

    void* p2 = dst.allocate(32);
    ASSERT_NE(p2, nullptr);
    EXPECT_EQ(dst.allocate(32), nullptr);

    dst.deallocate(p);
    void* p3 = dst.allocate(32);
    EXPECT_EQ(p3, p);
}

TEST(MultiPoolTest, MoveAssignmentAndSelfAssignment) {
    MultiPool dst(2, 1);
    MultiPool src(5, 2);
    void* p = src.allocate(128);
    ASSERT_NE(p, nullptr);
    std::memset(p, 85, 128);

    dst = std::move(src);
    EXPECT_EQ(src.getCap(), size_t{0});
    EXPECT_EQ(src.getAllocCount(), size_t{0});
    EXPECT_EQ(src.getMaxFrameSize(), size_t{0});
    EXPECT_EQ(src.allocate(16), nullptr);

    EXPECT_EQ(dst.getCap(), size_t{2});
    EXPECT_EQ(dst.getAllocCount(), size_t{5});
    EXPECT_EQ(dst.getMaxFrameSize(), size_t{256});
    EXPECT_EQ(static_cast<std::byte*>(p)[127], std::byte{85});

    MultiPool* self = &dst;
    dst = std::move(*self);
    EXPECT_EQ(dst.getCap(), size_t{2});
    EXPECT_EQ(dst.getAllocCount(), size_t{5});
    EXPECT_EQ(dst.getMaxFrameSize(), size_t{256});

    dst.deallocate(p);
    ASSERT_NE(dst.allocate(128), nullptr);
}

TEST(MultiPoolTest, DeallocateIgnoresForeignPointers) {
    MultiPool mp(4, 2);
    MultiPool otherPool(4, 2);

    void* p1 = mp.allocate(32);
    void* otherPtr = otherPool.allocate(32);
    ASSERT_NE(p1, nullptr);
    ASSERT_NE(otherPtr, nullptr);

    std::uint64_t stackVar = 42;
    auto heapVar = std::make_unique<std::uint64_t>(99);

    mp.deallocate(nullptr);
    mp.deallocate(&stackVar);
    mp.deallocate(heapVar.get());
    mp.deallocate(otherPtr);

    void* p2 = mp.allocate(32);
    ASSERT_NE(p2, nullptr);
    EXPECT_EQ(mp.allocate(32), nullptr);

    mp.deallocate(p1);
    mp.deallocate(p2);
    otherPool.deallocate(otherPtr);
}

TEST(MultiPoolTest, LargeAllocCountAndCapOverflowDoNotCrash) {
    MultiPool overflowFrame(65, std::numeric_limits<size_t>::max());
    EXPECT_EQ(overflowFrame.getAllocCount(), size_t{65});
    EXPECT_EQ(overflowFrame.allocate(1), nullptr);
    EXPECT_EQ(overflowFrame.allocate(16), nullptr);
    EXPECT_EQ(overflowFrame.allocate(64), nullptr);
    EXPECT_EQ(overflowFrame.allocate(1024), nullptr);

    MultiPool overflowCap(4, std::numeric_limits<size_t>::max() / 16);
    EXPECT_EQ(overflowCap.getAllocCount(), size_t{4});
    EXPECT_EQ(overflowCap.allocate(16), nullptr);
    EXPECT_EQ(overflowCap.allocate(32), nullptr);
    EXPECT_EQ(overflowCap.allocate(128), nullptr);
}