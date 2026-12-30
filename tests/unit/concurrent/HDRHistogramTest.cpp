#include <gtest/gtest.h>

#include <cstdint>

#include "tachyon/core/HDRHistogram.hpp"

TEST(HDRHistogramTest, BasicAndBimodal) {
    HDRHistogram hist(1, 100'000'000LL, 3);
    ASSERT_TRUE(hist.isValid());
    EXPECT_EQ(hist.totalCount(), 0);
    EXPECT_EQ(hist.overflowCount(), 0U);

    for (int i = 0; i < 9900; ++i) {
        EXPECT_TRUE(hist.record(50));
    }
    for (int i = 0; i < 100; ++i) {
        EXPECT_TRUE(hist.record(5'000'000));
    }

    EXPECT_EQ(hist.totalCount(), 10000);
    EXPECT_EQ(hist.overflowCount(), 0U);
    EXPECT_GE(hist.percentile(50.0), 49);
    EXPECT_LE(hist.percentile(50.0), 51);
    EXPECT_GE(hist.percentile(99.5), 4'950'000);
    EXPECT_LE(hist.percentile(99.5), 5'050'000);
}

TEST(HDRHistogramTest, OverflowMergeReset) {
    HDRHistogram a(1, 1000, 3);
    HDRHistogram b(1, 1000, 3);
    ASSERT_TRUE(a.isValid());
    ASSERT_TRUE(b.isValid());

    EXPECT_TRUE(a.record(10));
    EXPECT_FALSE(a.record(2000));
    EXPECT_EQ(a.overflowCount(), 1U);

    EXPECT_TRUE(b.record(20));
    EXPECT_TRUE(b.record(500));

    a.merge(b);
    EXPECT_EQ(a.totalCount(), 3);
    EXPECT_EQ(a.overflowCount(), 1U);
    EXPECT_GE(a.max(), 500);

    a.reset();
    EXPECT_EQ(a.totalCount(), 0);
    EXPECT_EQ(a.overflowCount(), 0U);
}
