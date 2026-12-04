#include <gtest/gtest.h>

#include <utility>

#include "tachyon/memory/UniquePtr.hpp"

namespace {

struct TrackedObject {
    static inline int alive = 0;
    static inline int destroyed = 0;
    int value = 0;

    explicit TrackedObject(int v = 0) : value(v) {
        alive++;
    }

    ~TrackedObject() {
        alive--;
        destroyed++;
    }
};

}

static_assert(sizeof(UniquePtr<int>) == 8);

TEST(UniquePtrTest, DefaultConstructedIsEmpty) {
    UniquePtr<int> ptr;
    EXPECT_EQ(ptr.get(), nullptr);
    EXPECT_FALSE(static_cast<bool>(ptr));
}

TEST(UniquePtrTest, DereferenceAndBoolConversion) {
    TrackedObject::alive = 0;
    TrackedObject::destroyed = 0;

    UniquePtr<TrackedObject> ptr(new TrackedObject(77));
    ASSERT_TRUE(static_cast<bool>(ptr));
    EXPECT_EQ((*ptr).value, 77);
    EXPECT_EQ(ptr->value, 77);

    ptr->value = 99;
    EXPECT_EQ((*ptr).value, 99);
}

TEST(UniquePtrTest, ReleaseDropsOwnershipWithoutDeleting) {
    TrackedObject::alive = 0;
    TrackedObject::destroyed = 0;

    UniquePtr<TrackedObject> ptr(new TrackedObject(10));
    EXPECT_EQ(TrackedObject::alive, 1);

    TrackedObject* raw = ptr.release();
    EXPECT_EQ(ptr.get(), nullptr);
    EXPECT_FALSE(static_cast<bool>(ptr));
    ASSERT_NE(raw, nullptr);
    EXPECT_EQ(TrackedObject::alive, 1);
    EXPECT_EQ(TrackedObject::destroyed, 0);
    EXPECT_EQ(raw->value, 10);

    delete raw;
    EXPECT_EQ(TrackedObject::alive, 0);
    EXPECT_EQ(TrackedObject::destroyed, 1);
}

TEST(UniquePtrTest, ResetDeletesOldAndSetsNew) {
    TrackedObject::alive = 0;
    TrackedObject::destroyed = 0;

    UniquePtr<TrackedObject> ptr(new TrackedObject(1));
    EXPECT_EQ(TrackedObject::alive, 1);

    ptr.reset(new TrackedObject(2));
    EXPECT_EQ(TrackedObject::alive, 1);
    EXPECT_EQ(TrackedObject::destroyed, 1);
    ASSERT_TRUE(static_cast<bool>(ptr));
    EXPECT_EQ(ptr->value, 2);

    ptr.reset();
    EXPECT_EQ(TrackedObject::alive, 0);
    EXPECT_EQ(TrackedObject::destroyed, 2);
    EXPECT_EQ(ptr.get(), nullptr);
}

TEST(UniquePtrTest, SwapExchangesPointers) {
    UniquePtr<int> a(new int(11));
    UniquePtr<int> b(new int(22));

    a.swap(b);
    EXPECT_EQ(*a, 22);
    EXPECT_EQ(*b, 11);

    using std::swap;
    swap(a, b);
    EXPECT_EQ(*a, 11);
    EXPECT_EQ(*b, 22);
}

TEST(UniquePtrTest, MoveSemanticsAndSelfAssignmentTrackAliveCount) {
    TrackedObject::alive = 0;
    TrackedObject::destroyed = 0;
    {
        UniquePtr<TrackedObject> p1(new TrackedObject(5));
        EXPECT_EQ(TrackedObject::alive, 1);

        UniquePtr<TrackedObject> p2(std::move(p1));
        EXPECT_EQ(p1.get(), nullptr);
        ASSERT_NE(p2.get(), nullptr);
        EXPECT_EQ(p2->value, 5);
        EXPECT_EQ(TrackedObject::alive, 1);

        UniquePtr<TrackedObject> p3(new TrackedObject(9));
        EXPECT_EQ(TrackedObject::alive, 2);

        p3 = std::move(p2);
        EXPECT_EQ(p2.get(), nullptr);
        ASSERT_NE(p3.get(), nullptr);
        EXPECT_EQ(p3->value, 5);
        EXPECT_EQ(TrackedObject::alive, 1);

        UniquePtr<TrackedObject>* self = &p3;
        p3 = std::move(*self);
        ASSERT_NE(p3.get(), nullptr);
        EXPECT_EQ(p3->value, 5);
        EXPECT_EQ(TrackedObject::alive, 1);
    }
    EXPECT_EQ(TrackedObject::alive, 0);
    EXPECT_EQ(TrackedObject::destroyed, 2);
}

TEST(UniquePtrTest, DefaultDeleterSizeIsPointerSize) {
    EXPECT_EQ(sizeof(UniquePtr<int>), size_t{8});
    EXPECT_EQ(sizeof(UniquePtr<TrackedObject>), size_t{8});
}

TEST(UniquePtrTest, EmptyPointerDoesNotTriggerDestructor) {
    TrackedObject::alive = 0;
    TrackedObject::destroyed = 0;
    {
        UniquePtr<TrackedObject> empty;
        empty.reset(nullptr);
        EXPECT_EQ(empty.get(), nullptr);
    }
    EXPECT_EQ(TrackedObject::alive, 0);
    EXPECT_EQ(TrackedObject::destroyed, 0);
}

TEST(UniquePtrTest, SelfResetDoesNotDeleteObject) {
    TrackedObject::alive = 0;
    TrackedObject::destroyed = 0;
    {
        UniquePtr<TrackedObject> ptr(new TrackedObject(55));
        TrackedObject* raw = ptr.get();
        ptr.reset(raw);

        EXPECT_EQ(ptr.get(), raw);
        EXPECT_EQ(TrackedObject::alive, 1);
        EXPECT_EQ(TrackedObject::destroyed, 0);
        EXPECT_EQ(ptr->value, 55);
    }
    EXPECT_EQ(TrackedObject::alive, 0);
    EXPECT_EQ(TrackedObject::destroyed, 1);
}

TEST(UniquePtrTest, MoveAssignFromEmptyDeletesCurrentObject) {
    TrackedObject::alive = 0;
    TrackedObject::destroyed = 0;
    {
        UniquePtr<TrackedObject> target(new TrackedObject(10));
        UniquePtr<TrackedObject> empty;
        EXPECT_EQ(TrackedObject::alive, 1);

        target = std::move(empty);
        EXPECT_EQ(target.get(), nullptr);
        EXPECT_EQ(empty.get(), nullptr);
        EXPECT_EQ(TrackedObject::alive, 0);
        EXPECT_EQ(TrackedObject::destroyed, 1);
    }
    EXPECT_EQ(TrackedObject::alive, 0);
    EXPECT_EQ(TrackedObject::destroyed, 1);
}