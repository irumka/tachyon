#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <thread>
#include <vector>

#include "LinearizabilityChecker.hpp"
#include "tachyon/concurrent/AtomicUtils.hpp"
#include "tachyon/concurrent/FAAQueue.hpp"
#include "tachyon/concurrent/MPMCRingBuffer.hpp"
#include "tachyon/concurrent/MSQueue.hpp"
#include "tachyon/concurrent/SPSCRingBuffer.hpp"
#include "tachyon/concurrent/TreiberStack.hpp"

namespace {

template <typename PushFn, typename PopFn>
std::vector<OpEvent> runConcurrentWindow(
    int producers,
    int consumers,
    int opsPerThread,
    PushFn pushFn,
    PopFn popFn) {
    const int totalThreads = producers + consumers;
    std::vector<std::vector<OpEvent>> logs(static_cast<size_t>(totalThreads));
    SmartBarrier barrier(totalThreads);
    std::atomic<uint64_t> clock{1};
    std::atomic<int64_t> nextValue{1};

    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(totalThreads));

    for (int t = 0; t < producers; ++t) {
        threads.emplace_back([&, t] {
            auto& log = logs[static_cast<size_t>(t)];
            log.reserve(static_cast<size_t>(opsPerThread));
            barrier.arriveAndWait();
            for (int i = 0; i < opsPerThread; ++i) {
                int64_t val = nextValue.fetch_add(1, std::memory_order_relaxed);
                uint64_t inv = clock.fetch_add(1, std::memory_order_acq_rel);
                bool ok = pushFn(val);
                uint64_t resp = clock.fetch_add(1, std::memory_order_acq_rel);
                log.push_back(OpEvent{inv, resp, OpType::push, val, ok});
            }
        });
    }

    for (int t = 0; t < consumers; ++t) {
        const int idx = producers + t;
        threads.emplace_back([&, idx] {
            auto& log = logs[static_cast<size_t>(idx)];
            log.reserve(static_cast<size_t>(opsPerThread));
            barrier.arriveAndWait();
            for (int i = 0; i < opsPerThread; ++i) {
                int64_t out = 0;
                uint64_t inv = clock.fetch_add(1, std::memory_order_acq_rel);
                bool ok = popFn(out);
                uint64_t resp = clock.fetch_add(1, std::memory_order_acq_rel);
                log.push_back(OpEvent{inv, resp, OpType::pop, out, ok});
            }
        });
    }

    for (auto& th : threads) {
        th.join();
    }

    std::vector<OpEvent> all;
    all.reserve(static_cast<size_t>(totalThreads * opsPerThread));
    for (const auto& log : logs) {
        all.insert(all.end(), log.begin(), log.end());
    }
    return all;
}

}

TEST(LinearizabilityCheckerTest, ValidFifoHistory) {
    LinearizabilityChecker checker(StructureKind::fifoQueue);
    std::vector<OpEvent> ops{
        {1, 2, OpType::push, 10, true},
        {3, 4, OpType::push, 20, true},
        {5, 6, OpType::pop, 10, true},
        {7, 8, OpType::pop, 20, true},
        {9, 10, OpType::pop, 0, false},
    };
    EXPECT_TRUE(checker.check(ops));
}

TEST(LinearizabilityCheckerTest, DetectsBrokenFifoOrder) {
    LinearizabilityChecker checker(StructureKind::fifoQueue);
    std::vector<OpEvent> ops{
        {1, 2, OpType::push, 10, true},
        {3, 4, OpType::push, 20, true},
        {5, 6, OpType::pop, 20, true},
        {7, 8, OpType::pop, 10, true},
    };
    EXPECT_FALSE(checker.check(ops));
}

TEST(LinearizabilityCheckerTest, DetectsPopBeforePush) {
    LinearizabilityChecker checker(StructureKind::fifoQueue);
    std::vector<OpEvent> ops{
        {1, 2, OpType::pop, 10, true},
        {3, 4, OpType::push, 10, true},
    };
    EXPECT_FALSE(checker.check(ops));
}

TEST(LinearizabilityCheckerTest, DetectsBrokenLifoOrder) {
    LinearizabilityChecker checker(StructureKind::lifoStack);
    std::vector<OpEvent> ops{
        {1, 2, OpType::push, 10, true},
        {3, 4, OpType::push, 20, true},
        {5, 6, OpType::pop, 10, true},
        {7, 8, OpType::pop, 20, true},
    };
    EXPECT_FALSE(checker.check(ops));
}

TEST(LinearizabilityCheckerTest, SpscRingBuffer) {
    LinearizabilityChecker checker(StructureKind::fifoQueue, 16);
    for (int round = 0; round < 50; ++round) {
        SPSCRingBuffer<int64_t> q(16);
        auto ops = runConcurrentWindow(
            1, 1, 6,
            [&](int64_t v) { return q.tryPush(v); },
            [&](int64_t& out) { return q.tryPop(out); });
        EXPECT_TRUE(checker.check(ops)) << "round=" << round;
    }
}

TEST(LinearizabilityCheckerTest, MpmcRingBuffer) {
    LinearizabilityChecker checker(StructureKind::fifoQueue, 16);
    for (int round = 0; round < 50; ++round) {
        MPMCRingBuffer<int64_t> q(16);
        auto ops = runConcurrentWindow(
            2, 2, 3,
            [&](int64_t v) { return q.tryPush(v); },
            [&](int64_t& out) { return q.tryPop(out); });
        EXPECT_TRUE(checker.check(ops)) << "round=" << round;
    }
}

TEST(LinearizabilityCheckerTest, MsQueue) {
    LinearizabilityChecker checker(StructureKind::fifoQueue);
    for (int round = 0; round < 50; ++round) {
        MSQueue<int64_t> q;
        auto ops = runConcurrentWindow(
            2, 2, 3,
            [&](int64_t v) { return q.push(v); },
            [&](int64_t& out) { return q.pop(out); });
        EXPECT_TRUE(checker.check(ops)) << "round=" << round;
    }
}

TEST(LinearizabilityCheckerTest, TreiberStack) {
    LinearizabilityChecker checker(StructureKind::lifoStack);
    for (int round = 0; round < 50; ++round) {
        TreiberStack<int64_t> s;
        auto ops = runConcurrentWindow(
            2, 2, 3,
            [&](int64_t v) { return s.push(v); },
            [&](int64_t& out) { return s.pop(out); });
        EXPECT_TRUE(checker.check(ops)) << "round=" << round;
    }
}

TEST(LinearizabilityCheckerTest, FaaQueue) {
    LinearizabilityChecker checker(StructureKind::fifoQueue);
    for (int round = 0; round < 50; ++round) {
        FAAQueue<int64_t, 16> q;
        auto ops = runConcurrentWindow(
            2, 2, 3,
            [&](int64_t v) { return q.enqueue(v); },
            [&](int64_t& out) { return q.dequeue(out); });
        EXPECT_TRUE(checker.check(ops)) << "round=" << round;
    }
}
