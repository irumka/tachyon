#include <gtest/gtest.h>

#include <cstddef>
#include <utility>

#include "tachyon/memory/MallocBuffer.hpp"

TEST(MallocBufferTest, ZeroSizeDoesNotCrash) {
    MallocBuffer buf(0);
    EXPECT_EQ(buf.getSize(), size_t{0});
}

TEST(MallocBufferTest, WriteAndReadBuffer) {
    size_t size = 256;
    MallocBuffer buf(size);
    ASSERT_NE(buf.getPtr(), nullptr);
    EXPECT_EQ(buf.getSize(), size);

    std::byte* ptr = buf.getPtr();
    for (size_t i = 0; i < size; i++) {
        ptr[i] = static_cast<std::byte>(i % 256);
    }
    for (size_t i = 0; i < size; i++) {
        EXPECT_EQ(ptr[i], static_cast<std::byte>(i % 256));
    }
}

TEST(MallocBufferTest, MoveConstructorTransfersOwnership) {
    size_t size = 128;
    MallocBuffer src(size);
    ASSERT_NE(src.getPtr(), nullptr);

    std::byte* rawPtr = src.getPtr();
    rawPtr[0] = std::byte{42};
    rawPtr[size - 1] = std::byte{99};

    MallocBuffer dst(std::move(src));
    EXPECT_EQ(src.getPtr(), nullptr);
    EXPECT_EQ(src.getSize(), size_t{0});
    EXPECT_EQ(dst.getPtr(), rawPtr);
    EXPECT_EQ(dst.getSize(), size);
    EXPECT_EQ(dst.getPtr()[0], std::byte{42});
    EXPECT_EQ(dst.getPtr()[size - 1], std::byte{99});
}

TEST(MallocBufferTest, MoveAssignmentTransfersOwnership) {
    MallocBuffer dst(64);
    MallocBuffer src(128);
    ASSERT_NE(dst.getPtr(), nullptr);
    ASSERT_NE(src.getPtr(), nullptr);

    std::byte* srcPtr = src.getPtr();
    srcPtr[0] = std::byte{17};
    srcPtr[127] = std::byte{88};

    dst = std::move(src);
    EXPECT_EQ(src.getPtr(), nullptr);
    EXPECT_EQ(src.getSize(), size_t{0});
    EXPECT_EQ(dst.getPtr(), srcPtr);
    EXPECT_EQ(dst.getSize(), size_t{128});
    EXPECT_EQ(dst.getPtr()[0], std::byte{17});
    EXPECT_EQ(dst.getPtr()[127], std::byte{88});
}

TEST(MallocBufferTest, MoveSelfAssignmentKeepsBufferIntact) {
    MallocBuffer buf(64);
    ASSERT_NE(buf.getPtr(), nullptr);

    std::byte* rawPtr = buf.getPtr();
    rawPtr[0] = std::byte{55};
    rawPtr[63] = std::byte{77};

    MallocBuffer* self = &buf;
    buf = std::move(*self);

    EXPECT_EQ(buf.getPtr(), rawPtr);
    EXPECT_EQ(buf.getSize(), size_t{64});
    EXPECT_EQ(buf.getPtr()[0], std::byte{55});
    EXPECT_EQ(buf.getPtr()[63], std::byte{77});
}