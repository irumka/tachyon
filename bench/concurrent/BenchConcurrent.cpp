#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <mimalloc.h>
#include "tachyon/concurrent/AtomicUtils.hpp"
#include "tachyon/concurrent/FAAQueue.hpp"
#include "tachyon/concurrent/MPMCRingBuffer.hpp"
#include "tachyon/concurrent/MSQueue.hpp"
#include "tachyon/concurrent/SPSCRingBuffer.hpp"
#include "tachyon/concurrent/ThreadSavePool.hpp"
#include "tachyon/core/HDRHistogram.hpp"
#include "tachyon/core/TSC.hpp"

namespace {

class MutexPool {
    std::mutex mtx_;
    std::vector<void*> freeList_;
    size_t blockSize_;
public:
    explicit MutexPool(size_t blockSize) : blockSize_(blockSize) {
    }

    ~MutexPool() {
        for (void* p : freeList_) {
            std::free(p);
        }
    }

    [[nodiscard]] void* allocate() {
        std::lock_guard<std::mutex> lock(mtx_);
        if (!freeList_.empty()) {
            void* p = freeList_.back();
            freeList_.pop_back();
            return p;
        }
        return std::malloc(blockSize_);
    }

    void deallocate(void* p) {
        std::lock_guard<std::mutex> lock(mtx_);
        freeList_.push_back(p);
    }
};

struct BenchRow {
    std::string name;
    uint64_t p50 = 0;
    uint64_t p99 = 0;
    uint64_t p999 = 0;
    uint64_t p9999 = 0;
    uint64_t maxVal = 0;
    uint64_t overflow = 0;
};

BenchRow summarize(const std::string& name, const HDRHistogram& h) {
    return BenchRow{
        name,
        ticksToNanoseconds(static_cast<uint64_t>(h.percentile(50.0))),
        ticksToNanoseconds(static_cast<uint64_t>(h.percentile(99.0))),
        ticksToNanoseconds(static_cast<uint64_t>(h.percentile(99.9))),
        ticksToNanoseconds(static_cast<uint64_t>(h.percentile(99.99))),
        ticksToNanoseconds(static_cast<uint64_t>(h.max())),
        h.overflowCount(),
    };
}

void printTable(const std::vector<BenchRow>& rows) {
    std::cout << std::left << std::setw(34) << "Benchmark"
              << std::right << std::setw(10) << "p50(ns)"
              << std::setw(10) << "p99(ns)"
              << std::setw(12) << "p99.9(ns)"
              << std::setw(12) << "p99.99(ns)"
              << std::setw(12) << "max(ns)"
              << std::setw(10) << "ovf" << "\n";
    std::cout << std::string(100, '-') << "\n";
    for (const auto& r : rows) {
        std::cout << std::left << std::setw(34) << r.name
                  << std::right << std::setw(10) << r.p50
                  << std::setw(10) << r.p99
                  << std::setw(12) << r.p999
                  << std::setw(12) << r.p9999
                  << std::setw(12) << r.maxVal
                  << std::setw(10) << r.overflow << "\n";
    }
}

BenchRow benchTimerOverhead(uint64_t iters) {
    pinThreadToCore(0);
    HDRHistogram hist(1, 10'000'000'000LL, 3);
    for (uint64_t i = 0; i < 10000; ++i) {
        uint64_t t0 = startMeasurement();
        uint64_t t1 = finishMeasurement();
        (void)t0;
        (void)t1;
    }
    for (uint64_t i = 0; i < iters; ++i) {
        uint64_t t0 = startMeasurement();
        uint64_t t1 = finishMeasurement();
        if (t1 >= t0) {
            hist.record(static_cast<int64_t>(t1 - t0));
        }
    }
    return summarize("Timer (lfence+rdtsc/rdtscp)", hist);
}

BenchRow benchSpscPingPong(uint64_t iters, uint64_t periodTicks) {
    SPSCRingBuffer<uint64_t> a2b(1024);
    SPSCRingBuffer<uint64_t> b2a(1024);
    std::atomic<bool> stop{false};
    SmartBarrier barrier(2);
    HDRHistogram hist(1, 10'000'000'000LL, 3);

    std::thread pong([&] {
        pinThreadToCore(2);
        barrier.arriveAndWait();
        uint64_t val = 0;
        while (!stop.load(std::memory_order_relaxed)) {
            if (a2b.tryPop(val)) {
                while (!b2a.tryPush(val)) {
                    cpuPause();
                }
            } else {
                cpuPause();
            }
        }
    });

    pinThreadToCore(0);
    barrier.arriveAndWait();

    uint64_t scheduled = startMeasurement();
    for (uint64_t i = 0; i < iters; ++i) {
        scheduled += periodTicks;
        while (startMeasurement() < scheduled) {
            cpuPause();
        }
        while (!a2b.tryPush(scheduled)) {
            cpuPause();
        }
        uint64_t echoed = 0;
        while (!b2a.tryPop(echoed)) {
            cpuPause();
        }
        uint64_t done = finishMeasurement();
        if (done >= echoed) {
            hist.record(static_cast<int64_t>((done - echoed) / 2));
        }
    }

    stop.store(true, std::memory_order_relaxed);
    pong.join();
    return summarize("SPSC Ping-Pong (one-way)", hist);
}

template <typename Queue, typename PushFn, typename PopFn>
BenchRow benchQueueOpenLoop(const std::string& name, uint64_t iters, uint64_t periodTicks, Queue& q, PushFn pushFn, PopFn popFn) {
    SmartBarrier barrier(2);
    HDRHistogram hist(1, 10'000'000'000LL, 3);

    std::thread consumer([&] {
        pinThreadToCore(2);
        barrier.arriveAndWait();
        uint64_t ts = 0;
        for (uint64_t i = 0; i < iters; ++i) {
            while (!popFn(q, ts)) {
                cpuPause();
            }
            uint64_t now = finishMeasurement();
            if (now >= ts) {
                hist.record(static_cast<int64_t>(now - ts));
            }
        }
    });

    pinThreadToCore(0);
    barrier.arriveAndWait();
    uint64_t scheduled = startMeasurement();
    for (uint64_t i = 0; i < iters; ++i) {
        scheduled += periodTicks;
        while (startMeasurement() < scheduled) {
            cpuPause();
        }
        while (!pushFn(q, scheduled)) {
            cpuPause();
        }
    }

    consumer.join();
    return summarize(name, hist);
}

template <typename AllocFn, typename FreeFn>
BenchRow benchAllocLocal(const std::string& name, uint64_t iters, uint64_t periodTicks, AllocFn allocFn, FreeFn freeFn) {
    pinThreadToCore(0);
    HDRHistogram hist(1, 10'000'000'000LL, 3);
    for (uint64_t i = 0; i < 4096; ++i) {
        void* p = allocFn();
        *static_cast<volatile uint8_t*>(p) = 1;
        freeFn(p);
    }
    uint64_t scheduled = startMeasurement();
    for (uint64_t i = 0; i < iters; ++i) {
        scheduled += periodTicks;
        while (startMeasurement() < scheduled) {
            cpuPause();
        }
        void* p = allocFn();
        *static_cast<volatile uint8_t*>(p) = 1;
        freeFn(p);
        uint64_t done = finishMeasurement();
        if (done >= scheduled) {
            hist.record(static_cast<int64_t>(done - scheduled));
        }
    }
    return summarize(name, hist);
}

template <typename AllocFn, typename FreeFn>
BenchRow benchAllocCrossThread(const std::string& name, int pairs, uint64_t itersPerPair, uint64_t periodTicks, AllocFn allocFn, FreeFn freeFn) {
    HDRHistogram merged(1, 10'000'000'000LL, 3);
    std::vector<HDRHistogram> hists;
    hists.reserve(static_cast<size_t>(pairs));
    for (int i = 0; i < pairs; ++i) {
        hists.emplace_back(1, 10'000'000'000LL, 3);
    }

    SmartBarrier barrier(pairs * 2);
    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(pairs * 2));

    struct Msg {
        void* ptr;
        uint64_t scheduled;
    };
    std::vector<std::unique_ptr<SPSCRingBuffer<Msg>>> queues;
    queues.reserve(static_cast<size_t>(pairs));
    for (int i = 0; i < pairs; ++i) {
        queues.push_back(std::make_unique<SPSCRingBuffer<Msg>>(4096));
    }

    for (int i = 0; i < pairs; ++i) {
        threads.emplace_back([&, i] {
            pinThreadToCore(i * 2);
            for (uint64_t w = 0; w < 2048; ++w) {
                void* p = allocFn();
                while (!queues[static_cast<size_t>(i)]->tryPush(Msg{p, 0})) {
                    cpuPause();
                }
            }
            barrier.arriveAndWait();
            uint64_t scheduled = startMeasurement();
            for (uint64_t k = 0; k < itersPerPair; ++k) {
                scheduled += periodTicks;
                while (startMeasurement() < scheduled) {
                    cpuPause();
                }
                void* p = allocFn();
                *static_cast<volatile uint8_t*>(p) = 1;
                while (!queues[static_cast<size_t>(i)]->tryPush(Msg{p, scheduled})) {
                    cpuPause();
                }
            }
        });
        threads.emplace_back([&, i] {
            pinThreadToCore(i * 2 + 1);
            Msg msg{};
            for (uint64_t w = 0; w < 2048; ++w) {
                while (!queues[static_cast<size_t>(i)]->tryPop(msg)) {
                    cpuPause();
                }
                freeFn(msg.ptr);
            }
            barrier.arriveAndWait();
            auto& h = hists[static_cast<size_t>(i)];
            for (uint64_t k = 0; k < itersPerPair; ++k) {
                while (!queues[static_cast<size_t>(i)]->tryPop(msg)) {
                    cpuPause();
                }
                freeFn(msg.ptr);
                uint64_t done = finishMeasurement();
                if (done >= msg.scheduled) {
                    h.record(static_cast<int64_t>(done - msg.scheduled));
                }
            }
        });
    }

    for (auto& th : threads) {
        th.join();
    }
    for (const auto& h : hists) {
        merged.merge(h);
    }
    return summarize(name, merged);
}

}

int main() {
    double ghz = calibrate(5);
    uint64_t periodTicks = static_cast<uint64_t>(ghz * 500.0);
    std::cout << "Calibrated TSC: " << std::fixed << std::setprecision(3) << ghz << " GHz\n\n";

    std::vector<BenchRow> rows;
    rows.push_back(benchTimerOverhead(100'000));
    rows.push_back(benchSpscPingPong(50'000, static_cast<uint64_t>(ghz * 2000.0)));

    {
        MSQueue<uint64_t> q;
        rows.push_back(benchQueueOpenLoop(
            "MSQueue (1P1C open-loop)",
            100'000,
            periodTicks,
            q,
            [](auto& queue, uint64_t v) { return queue.push(v); },
            [](auto& queue, uint64_t& out) { return queue.pop(out); }));
    }
    {
        MPMCRingBuffer<uint64_t> q(4096);
        rows.push_back(benchQueueOpenLoop(
            "MPMCRingBuffer (1P1C open-loop)",
            100'000,
            periodTicks,
            q,
            [](auto& queue, uint64_t v) { return queue.tryPush(v); },
            [](auto& queue, uint64_t& out) { return queue.tryPop(out); }));
    }
    {
        FAAQueue<uint64_t, 64> q;
        rows.push_back(benchQueueOpenLoop(
            "FAAQueue (1P1C open-loop)",
            100'000,
            periodTicks,
            q,
            [](auto& queue, uint64_t v) { return queue.enqueue(v); },
            [](auto& queue, uint64_t& out) { return queue.dequeue(out); }));
    }

    {
        ThreadSavePool pool;
        rows.push_back(benchAllocLocal(
            "ThreadSavePool (local 64B)",
            100'000,
            periodTicks,
            [&] { return pool.allocate(64); },
            [&](void* p) { pool.deallocate(p); }));
        rows.push_back(benchAllocCrossThread(
            "ThreadSavePool (1P->1C 64B)",
            1,
            100'000,
            periodTicks,
            [&] { return pool.allocate(64); },
            [&](void* p) { pool.deallocate(p); }));
        rows.push_back(benchAllocCrossThread(
            "ThreadSavePool (4P->4C 64B)",
            4,
            50'000,
            periodTicks,
            [&] { return pool.allocate(64); },
            [&](void* p) { pool.deallocate(p); }));
    }
    {
        rows.push_back(benchAllocLocal(
            "malloc/free (local 64B)",
            100'000,
            periodTicks,
            [] { return std::malloc(64); },
            [](void* p) { std::free(p); }));
        rows.push_back(benchAllocCrossThread(
            "malloc/free (1P->1C 64B)",
            1,
            100'000,
            periodTicks,
            [] { return std::malloc(64); },
            [](void* p) { std::free(p); }));
        rows.push_back(benchAllocCrossThread(
            "malloc/free (4P->4C 64B)",
            4,
            50'000,
            periodTicks,
            [] { return std::malloc(64); },
            [](void* p) { std::free(p); }));
    }
    {
        MutexPool mpool(64);
        rows.push_back(benchAllocLocal(
            "MutexPool (local 64B)",
            100'000,
            periodTicks,
            [&] { return mpool.allocate(); },
            [&](void* p) { mpool.deallocate(p); }));
        rows.push_back(benchAllocCrossThread(
            "MutexPool (1P->1C 64B)",
            1,
            100'000,
            periodTicks,
            [&] { return mpool.allocate(); },
            [&](void* p) { mpool.deallocate(p); }));
        rows.push_back(benchAllocCrossThread(
            "MutexPool (4P->4C 64B)",
            4,
            50'000,
            periodTicks,
            [&] { return mpool.allocate(); },
            [&](void* p) { mpool.deallocate(p); }));
    }
    {
        rows.push_back(benchAllocLocal(
            "mimalloc (local 64B)",
            100'000,
            periodTicks,
            [] { return mi_malloc(64); },
            [](void* p) { mi_free(p); }));
        rows.push_back(benchAllocCrossThread(
            "mimalloc (1P->1C 64B)",
            1,
            100'000,
            periodTicks,
            [] { return mi_malloc(64); },
            [](void* p) { mi_free(p); }));
        rows.push_back(benchAllocCrossThread(
            "mimalloc (4P->4C 64B)",
            4,
            50'000,
            periodTicks,
            [] { return mi_malloc(64); },
            [](void* p) { mi_free(p); }));
    }

    printTable(rows);
    return 0;
}
