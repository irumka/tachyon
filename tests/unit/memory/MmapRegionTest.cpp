#include <gtest/gtest.h>

#include <cstddef>
#include <utility>

#include "tachyon/memory/MmapRegion.hpp"

TEST(MmapRegionTest, ZeroSizeReturnsNullMemory) {
    MmapRegion region(0);
    EXPECT_EQ(region.GetMemory(), nullptr);
}

TEST(MmapRegionTest, AllocateWriteAndReadEdges) {
    size_t size = 8192;
    MmapRegion region(size);
    ASSERT_NE(region.GetMemory(), nullptr);

    auto* bytes = static_cast<std::byte*>(region.GetMemory());
    bytes[0] = std::byte{11};
    bytes[size / 2] = std::byte{22};
    bytes[size - 1] = std::byte{33};

    EXPECT_EQ(bytes[0], std::byte{11});
    EXPECT_EQ(bytes[size / 2], std::byte{22});
    EXPECT_EQ(bytes[size - 1], std::byte{33});
}

TEST(MmapRegionTest, MoveConstructorTransfersMemory) {
    size_t size = 4096;
    MmapRegion src(size);
    ASSERT_NE(src.GetMemory(), nullptr);

    void* rawPtr = src.GetMemory();
    auto* bytes = static_cast<std::byte*>(rawPtr);
    bytes[0] = std::byte{41};
    bytes[size - 1] = std::byte{82};

    MmapRegion dst(std::move(src));
    EXPECT_EQ(src.GetMemory(), nullptr);
    EXPECT_EQ(dst.GetMemory(), rawPtr);

    auto* dstBytes = static_cast<std::byte*>(dst.GetMemory());
    EXPECT_EQ(dstBytes[0], std::byte{41});
    EXPECT_EQ(dstBytes[size - 1], std::byte{82});
}

TEST(MmapRegionTest, MoveAssignmentTransfersMemory) {
    size_t srcSize = 8192;
    MmapRegion dst(4096);
    MmapRegion src(srcSize);
    ASSERT_NE(dst.GetMemory(), nullptr);
    ASSERT_NE(src.GetMemory(), nullptr);

    void* srcPtr = src.GetMemory();
    auto* srcBytes = static_cast<std::byte*>(srcPtr);
    srcBytes[0] = std::byte{55};
    srcBytes[srcSize - 1] = std::byte{95};

    dst = std::move(src);
    EXPECT_EQ(src.GetMemory(), nullptr);
    EXPECT_EQ(dst.GetMemory(), srcPtr);

    auto* dstBytes = static_cast<std::byte*>(dst.GetMemory());
    EXPECT_EQ(dstBytes[0], std::byte{55});
    EXPECT_EQ(dstBytes[srcSize - 1], std::byte{95});
}

TEST(MmapRegionTest, MoveSelfAssignmentKeepsRegionValid) {
    size_t size = 4096;
    MmapRegion region(size);
    ASSERT_NE(region.GetMemory(), nullptr);

    void* rawPtr = region.GetMemory();
    auto* bytes = static_cast<std::byte*>(rawPtr);
    bytes[0] = std::byte{77};
    bytes[size - 1] = std::byte{88};

    MmapRegion* self = &region;
    region = std::move(*self);

    EXPECT_EQ(region.GetMemory(), rawPtr);
    EXPECT_EQ(bytes[0], std::byte{77});
    EXPECT_EQ(bytes[size - 1], std::byte{88});
}