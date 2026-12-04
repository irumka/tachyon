#include <gtest/gtest.h>

#include "tachyon/memory/ObjectPool.hpp"

namespace {

struct TestPayload {
    int a = 0;
    double b = 0.0;
};

struct DtorCounter {
    static inline int destroyed = 0;
    int id = 0;

    explicit DtorCounter(int i = 0) : id(i) {}
    DtorCounter(const DtorCounter&) = default;

    ~DtorCounter() {
        destroyed++;
    }
};

}

TEST(ObjectPoolTest, CreateAndAccessObject) {
    ObjectPool<TestPayload> pool(4);
    TestPayload* obj = pool.create(TestPayload{42, 3.14});
    ASSERT_NE(obj, nullptr);
    EXPECT_EQ(obj->a, 42);
    EXPECT_DOUBLE_EQ(obj->b, 3.14);

    obj->a = 100;
    obj->b = 2.71;
    EXPECT_EQ(obj->a, 100);
    EXPECT_DOUBLE_EQ(obj->b, 2.71);

    pool.destroy(obj);
}

TEST(ObjectPoolTest, PoolExhaustionReturnsNullptr) {
    ObjectPool<TestPayload> pool(2);
    TestPayload* p1 = pool.create(TestPayload{1, 1.0});
    TestPayload* p2 = pool.create(TestPayload{2, 2.0});
    ASSERT_NE(p1, nullptr);
    ASSERT_NE(p2, nullptr);

    EXPECT_EQ(pool.create(TestPayload{3, 3.0}), nullptr);

    pool.destroy(p1);
    pool.destroy(p2);
}

TEST(ObjectPoolTest, DestroyInvokesDestructor) {
    DtorCounter::destroyed = 0;
    ObjectPool<DtorCounter> pool(4);

    DtorCounter* obj = pool.create(DtorCounter{7});
    ASSERT_NE(obj, nullptr);
    EXPECT_EQ(obj->id, 7);

    int destroyedBefore = DtorCounter::destroyed;
    pool.destroy(obj);
    EXPECT_EQ(DtorCounter::destroyed, destroyedBefore + 1);
}

TEST(ObjectPoolTest, DestroyNullptrIsSafeNoOp) {
    DtorCounter::destroyed = 0;
    ObjectPool<DtorCounter> pool(4);
    pool.destroy(nullptr);
    EXPECT_EQ(DtorCounter::destroyed, 0);
}

TEST(ObjectPoolTest, ReusesFreedSlotAfterDestroy) {
    ObjectPool<TestPayload> pool(1);
    TestPayload* first = pool.create(TestPayload{1, 1.5});
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(pool.create(TestPayload{2, 2.5}), nullptr);

    pool.destroy(first);

    TestPayload* second = pool.create(TestPayload{3, 3.5});
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(second, first);
    EXPECT_EQ(second->a, 3);
    EXPECT_DOUBLE_EQ(second->b, 3.5);

    pool.destroy(second);
}