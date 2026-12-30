#include <gtest/gtest.h>

#include <atomic>
#include <thread>

#include "tachyon/concurrent/EBR.hpp"

namespace {

struct TrackedObj {
    std::atomic<int>* destroyed = nullptr;
    ~TrackedObj() {
        if (destroyed != nullptr) {
            destroyed->fetch_add(1, std::memory_order_relaxed);
        }
    }
};

}

TEST(EBRTest, EpochAdvanceAndReclaim) {
    std::atomic<int> destroyed{0};
    {
        EBR ebr;
        std::thread worker([&] {
            ASSERT_TRUE(ebr.registerThread());
            {
                EpochGuard guard = ebr.makeGuard();
                for (int i = 0; i < 100; ++i) {
                    ebr.retire(new TrackedObj{&destroyed});
                }
            }
            for (int i = 0; i < 10; ++i) {
                ebr.tryAdvanceEpoch();
                ebr.tryDelete();
            }
            EXPECT_GT(destroyed.load(std::memory_order_acquire), 0);
            EXPECT_TRUE(ebr.unregisterThread());
        });
        worker.join();
    }
    EXPECT_EQ(destroyed.load(std::memory_order_acquire), 100);
}
