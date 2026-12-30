#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

#include "tachyon/concurrent/SeqLock.hpp"

namespace {

struct Snapshot {
    uint64_t a;
    uint64_t b;
    uint64_t c;
    uint64_t d;
};

}

TEST(SeqLockTest, ConsistentSnapshots) {
    SeqLock<Snapshot> lock(Snapshot{0, 0, 0, 0});
    std::atomic<bool> stop{false};

    std::vector<std::thread> readers;
    for (int r = 0; r < 4; ++r) {
        readers.emplace_back([&] {
            while (!stop.load(std::memory_order_relaxed)) {
                Snapshot snap = lock.read();
                EXPECT_EQ(snap.a, snap.b);
                EXPECT_EQ(snap.b, snap.c);
                EXPECT_EQ(snap.c, snap.d);
            }
        });
    }

    for (uint64_t i = 1; i <= 200'000; ++i) {
        lock.write(Snapshot{i, i, i, i});
    }
    stop.store(true, std::memory_order_relaxed);

    for (auto& th : readers) {
        th.join();
    }

    Snapshot finalSnap{};
    EXPECT_TRUE(lock.tryRead(finalSnap));
    EXPECT_EQ(finalSnap.a, 200'000U);
    EXPECT_EQ(finalSnap.d, 200'000U);
}
