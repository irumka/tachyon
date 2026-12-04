#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>

#include "tachyon/memory/Arena.hpp"

TEST(ArenaTest, ZeroCapacityAndZeroAllocation) {
    Arena emptyArena(0);
    EXPECT_EQ(emptyArena.getCap(), size_t{0});
    EXPECT_EQ(emptyArena.getSize(), size_t{0});
    EXPECT_EQ(emptyArena.Allocate(16), nullptr);

    Arena arena(64);
    EXPECT_EQ(arena.Allocate(0), nullptr);
    EXPECT_EQ(arena.getSize(), size_t{0});
}

TEST(ArenaTest, OverflowAndBoundaryReturnsNullptr) {
    Arena arena(64);
    EXPECT_EQ(arena.Allocate(std::numeric_limits<size_t>::max()), nullptr);
    EXPECT_EQ(arena.Allocate(65), nullptr);
    EXPECT_EQ(arena.getSize(), size_t{0});

    void* p1 = arena.Allocate(48);
    ASSERT_NE(p1, nullptr);
    EXPECT_EQ(arena.getSize(), size_t{48});

    EXPECT_EQ(arena.Allocate(17), nullptr);
    EXPECT_EQ(arena.getSize(), size_t{48});

    void* p2 = arena.Allocate(16);
    ASSERT_NE(p2, nullptr);
    EXPECT_EQ(arena.getSize(), size_t{64});

    EXPECT_EQ(arena.Allocate(1), nullptr);
}

TEST(ArenaTest, AlternatingSmallAndLargeSizesAreAlignedAndWritable) {
    Arena arena(256);

    void* p1 = arena.Allocate(1);
    void* p8 = arena.Allocate(8);
    void* p16 = arena.Allocate(16);
    void* p3 = arena.Allocate(3);
    void* p64 = arena.Allocate(64);

    ASSERT_NE(p1, nullptr);
    ASSERT_NE(p8, nullptr);
    ASSERT_NE(p16, nullptr);
    ASSERT_NE(p3, nullptr);
    ASSERT_NE(p64, nullptr);

    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p1) % 16, size_t{0});
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p8) % 16, size_t{0});
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p16) % 16, size_t{0});
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p3) % 16, size_t{0});
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p64) % 16, size_t{0});

    std::memset(p1, 11, 1);
    std::memset(p8, 22, 8);
    std::memset(p16, 33, 16);
    std::memset(p3, 44, 3);
    std::memset(p64, 55, 64);

    EXPECT_EQ(static_cast<std::byte*>(p1)[0], std::byte{11});
    EXPECT_EQ(static_cast<std::byte*>(p8)[7], std::byte{22});
    EXPECT_EQ(static_cast<std::byte*>(p16)[15], std::byte{33});
    EXPECT_EQ(static_cast<std::byte*>(p3)[2], std::byte{44});
    EXPECT_EQ(static_cast<std::byte*>(p64)[63], std::byte{55});
    EXPECT_EQ(arena.getSize(), size_t{128});
}

TEST(ArenaTest, ResetAllowsRefillingArena) {
    Arena arena(64);
    void* first = arena.Allocate(32);
    void* second = arena.Allocate(32);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(arena.Allocate(1), nullptr);

    arena.Reset();
    EXPECT_EQ(arena.getSize(), size_t{0});
    EXPECT_EQ(arena.getCap(), size_t{64});

    void* refilled = arena.Allocate(64);
    ASSERT_NE(refilled, nullptr);
    EXPECT_EQ(refilled, first);
    std::memset(refilled, 91, 64);
    EXPECT_EQ(static_cast<std::byte*>(refilled)[63], std::byte{91});
    EXPECT_EQ(arena.getSize(), size_t{64});
    EXPECT_EQ(arena.Allocate(1), nullptr);
}

TEST(ArenaTest, GetSizeAndGetCapAccuracy) {
    Arena arena(128);
    EXPECT_EQ(arena.getCap(), size_t{128});
    EXPECT_EQ(arena.getSize(), size_t{0});

    ASSERT_NE(arena.Allocate(5), nullptr);
    EXPECT_EQ(arena.getSize(), size_t{16});

    ASSERT_NE(arena.Allocate(16), nullptr);
    EXPECT_EQ(arena.getSize(), size_t{32});

    ASSERT_NE(arena.Allocate(33), nullptr);
    EXPECT_EQ(arena.getSize(), size_t{80});
    EXPECT_EQ(arena.getCap(), size_t{128});
}

TEST(ArenaTest, MoveConstructorResetsSource) {
    Arena src(256);
    void* p = src.Allocate(32);
    ASSERT_NE(p, nullptr);
    std::memset(p, 67, 32);

    Arena dst(std::move(src));
    EXPECT_EQ(src.getCap(), size_t{0});
    EXPECT_EQ(src.getSize(), size_t{0});
    EXPECT_EQ(src.Allocate(16), nullptr);

    EXPECT_EQ(dst.getCap(), size_t{256});
    EXPECT_EQ(dst.getSize(), size_t{32});
    EXPECT_EQ(static_cast<std::byte*>(p)[0], std::byte{67});
    EXPECT_EQ(static_cast<std::byte*>(p)[31], std::byte{67});

    ASSERT_NE(dst.Allocate(16), nullptr);
    EXPECT_EQ(dst.getSize(), size_t{48});
}

TEST(ArenaTest, MoveAssignmentAndSelfAssignment) {
    Arena dst(64);
    Arena src(256);
    void* p = src.Allocate(16);
    ASSERT_NE(p, nullptr);
    std::memset(p, 92, 16);

    dst = std::move(src);
    EXPECT_EQ(src.getCap(), size_t{0});
    EXPECT_EQ(src.getSize(), size_t{0});
    EXPECT_EQ(src.Allocate(16), nullptr);

    EXPECT_EQ(dst.getCap(), size_t{256});
    EXPECT_EQ(dst.getSize(), size_t{16});
    EXPECT_EQ(static_cast<std::byte*>(p)[15], std::byte{92});

    Arena* self = &dst;
    dst = std::move(*self);
    EXPECT_EQ(dst.getCap(), size_t{256});
    EXPECT_EQ(dst.getSize(), size_t{16});
    ASSERT_NE(dst.Allocate(16), nullptr);
    EXPECT_EQ(dst.getSize(), size_t{32});
}