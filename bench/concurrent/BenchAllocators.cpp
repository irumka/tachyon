#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <malloc.h>
#include <mimalloc.h>
#include <unistd.h>

#include "tachyon/concurrent/AtomicUtils.hpp"
#include "tachyon/concurrent/MPMCRingBuffer.hpp"
#include "tachyon/concurrent/SPSCRingBuffer.hpp"
#include "tachyon/concurrent/ThreadSavePool.hpp"
#include "tachyon/core/HDRHistogram.hpp"
#include "tachyon/core/TSC.hpp"

namespace {

struct Rng {
    uint64_t state;
    explicit Rng(uint64_t seed) noexcept : state(seed ? seed : 0x9e3779b97f4a7c15ULL) {
    }
    [[nodiscard]] uint64_t next() noexcept {
        uint64_t x = state;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        state = x;
        return x * 0x2545F4914F6CDD1DULL;
    }
};

inline void clobberPtr(void* p) noexcept {
    asm volatile("" : : "r"(p) : "memory");
}

inline void touchBlock(void* p, size_t sz, uint64_t tag) noexcept {
    auto* u = static_cast<uint64_t*>(p);
    *u = tag;
    if (sz >= 64) {
        static_cast<uint8_t*>(p)[sz - 1] = static_cast<uint8_t>(tag);
    }
    clobberPtr(p);
}

inline uint64_t readBlock(const void* p) noexcept {
    uint64_t v = *static_cast<const volatile uint64_t*>(p);
    return v;
}

size_t getVmRssBytes() noexcept {
    std::ifstream f("/proc/self/statm");
    size_t vmSize = 0;
    size_t rssPages = 0;
    if (f >> vmSize >> rssPages) {
        long ps = sysconf(_SC_PAGESIZE);
        return rssPages * static_cast<size_t>(ps > 0 ? ps : 4096);
    }
    return 0;
}

enum class AllocKind : uint8_t {
    glibcMalloc,
    miMalloc,
    tachyonPool
};

const char* allocName(AllocKind k) noexcept {
    switch (k) {
        case AllocKind::glibcMalloc: return "glibc_malloc";
        case AllocKind::miMalloc: return "mimalloc";
        case AllocKind::tachyonPool: return "ThreadSavePool";
    }
    return "";
}

struct AllocAdapter {
    AllocKind kind;
    ThreadSavePool* pool = nullptr;

    [[nodiscard]] inline void* alloc(size_t sz) noexcept {
        switch (kind) {
            case AllocKind::glibcMalloc: return std::malloc(sz);
            case AllocKind::miMalloc: return mi_malloc(sz);
            case AllocKind::tachyonPool: return pool->allocate(sz);
        }
        return nullptr;
    }

    [[nodiscard]] inline void* allocAligned(size_t align, size_t sz) noexcept {
        switch (kind) {
            case AllocKind::glibcMalloc: {
                void* p = nullptr;
                if (posix_memalign(&p, align, sz) != 0) {
                    return nullptr;
                }
                return p;
            }
            case AllocKind::miMalloc: return mi_malloc_aligned(sz, align);
            case AllocKind::tachyonPool: return pool->allocate(sz < align ? align : sz);
        }
        return nullptr;
    }

    inline void freePtr(void* p) noexcept {
        switch (kind) {
            case AllocKind::glibcMalloc: std::free(p); break;
            case AllocKind::miMalloc: mi_free(p); break;
            case AllocKind::tachyonPool: pool->deallocate(p); break;
        }
    }

    void trim() noexcept {
        switch (kind) {
            case AllocKind::glibcMalloc: malloc_trim(0); break;
            case AllocKind::miMalloc: mi_collect(true); break;
            case AllocKind::tachyonPool: break;
        }
    }
};

void printHeader(const std::string& title) {
    std::cout << "\n=== " << title << " ===\n";
    std::cout << std::left << std::setw(38) << "Case"
              << std::setw(16) << "Allocator"
              << std::right << std::setw(8) << "p50"
              << std::setw(9) << "p99"
              << std::setw(10) << "p99.9"
              << std::setw(10) << "p99.99"
              << std::setw(10) << "max"
              << std::setw(10) << "Mops/s" << "\n";
    std::cout << std::string(111, '-') << "\n";
}

void printRow(const std::string& label, AllocKind k, const HDRHistogram& h, double mops) {
    std::cout << std::left << std::setw(38) << label
              << std::setw(16) << allocName(k)
              << std::right << std::setw(8) << ticksToNanoseconds(static_cast<uint64_t>(h.percentile(50.0)))
              << std::setw(9) << ticksToNanoseconds(static_cast<uint64_t>(h.percentile(99.0)))
              << std::setw(10) << ticksToNanoseconds(static_cast<uint64_t>(h.percentile(99.9)))
              << std::setw(10) << ticksToNanoseconds(static_cast<uint64_t>(h.percentile(99.99)))
              << std::setw(10) << ticksToNanoseconds(static_cast<uint64_t>(h.max()))
              << std::setw(10) << std::fixed << std::setprecision(2) << mops << "\n";
}

void runSection1(const std::vector<AllocKind>& kinds, ThreadSavePool& pool) {
    printHeader("1. Local Fast-Path (LIFO vs FIFO Window, ns)");
    struct Case {
        const char* name;
        size_t window;
        size_t blockSize;
        size_t ops;
        bool fifo;
    };
    const std::array<Case, 6> cases{{
        {"LIFO 1K x 64B (L1/L2)", 1024, 64, 200'000, false},
        {"FIFO 1K x 64B (L1/L2)", 1024, 64, 200'000, true},
        {"FIFO 64K x 64B (L3)", 65536, 64, 200'000, true},
        {"FIFO 64K x 512B (L3/RAM)", 65536, 512, 150'000, true},
        {"FIFO 1M x 64B (RAM)", 1'048'576, 64, 200'000, true},
        {"FIFO 64K x 4KB (RAM)", 65536, 4096, 100'000, true},
    }};

    pinThreadToCore(0);
    for (const auto& c : cases) {
        for (AllocKind k : kinds) {
            AllocAdapter ad{k, &pool};
            std::vector<void*> ring(c.window, nullptr);
            for (size_t i = 0; i < c.window; ++i) {
                ring[i] = ad.alloc(c.blockSize);
                touchBlock(ring[i], c.blockSize, i);
            }

            HDRHistogram h(1, 10'000'000'000LL, 3);
            uint64_t wall0 = startMeasurement();
            if (c.fifo) {
                size_t idx = 0;
                for (size_t i = 0; i < c.ops; ++i) {
                    uint64_t t0 = startMeasurement();
                    uint64_t v = readBlock(ring[idx]);
                    ad.freePtr(ring[idx]);
                    void* p = ad.alloc(c.blockSize);
                    touchBlock(p, c.blockSize, v + 1);
                    uint64_t t1 = finishMeasurement();
                    ring[idx] = p;
                    idx = (idx + 1) & (c.window - 1);
                    if (t1 >= t0) {
                        h.record(static_cast<int64_t>(t1 - t0));
                    }
                }
            } else {
                for (size_t i = 0; i < c.ops; ++i) {
                    size_t idx = c.window - 1;
                    uint64_t t0 = startMeasurement();
                    uint64_t v = readBlock(ring[idx]);
                    ad.freePtr(ring[idx]);
                    void* p = ad.alloc(c.blockSize);
                    touchBlock(p, c.blockSize, v + 1);
                    uint64_t t1 = finishMeasurement();
                    ring[idx] = p;
                    if (t1 >= t0) {
                        h.record(static_cast<int64_t>(t1 - t0));
                    }
                }
            }
            uint64_t wall1 = finishMeasurement();
            double sec = static_cast<double>(ticksToNanoseconds(wall1 - wall0)) * 1e-9;
            printRow(c.name, k, h, (static_cast<double>(c.ops) / sec) * 1e-6);

            for (void* p : ring) {
                ad.freePtr(p);
            }
        }
    }
}

void runSection2(const std::vector<AllocKind>& kinds, ThreadSavePool& pool) {
    printHeader("2. HFT LOB Mixed-Size Churn (55% 32-64B, 25% 128-256B, 15% 512B-4K, 5% 16-64K)");
    pinThreadToCore(0);
    constexpr size_t ops = 300'000;
    constexpr size_t shortSlots = 512;
    constexpr size_t longSlots = 4096;

    auto pickSize = [](uint64_t r) noexcept -> size_t {
        uint64_t p = r % 100;
        if (p < 55) {
            return (r & 1) ? 64 : 32;
        }
        if (p < 80) {
            return (r & 1) ? 256 : 128;
        }
        if (p < 95) {
            static constexpr std::array<size_t, 4> med{512, 1024, 2048, 4096};
            return med[(r >> 8) & 3];
        }
        static constexpr std::array<size_t, 3> big{16384, 32768, 65536};
        return big[(r >> 8) % 3];
    };

    for (AllocKind k : kinds) {
        AllocAdapter ad{k, &pool};
        Rng rng(1337);
        std::vector<void*> shortLive(shortSlots, nullptr);
        std::vector<void*> longLive(longSlots, nullptr);

        for (size_t i = 0; i < shortSlots; ++i) {
            size_t sz = pickSize(rng.next());
            shortLive[i] = ad.alloc(sz);
            touchBlock(shortLive[i], sz, i);
        }
        for (size_t i = 0; i < longSlots; ++i) {
            size_t sz = pickSize(rng.next());
            longLive[i] = ad.alloc(sz);
            touchBlock(longLive[i], sz, i);
        }

        HDRHistogram h(1, 10'000'000'000LL, 3);
        uint64_t wall0 = startMeasurement();
        for (size_t i = 0; i < ops; ++i) {
            uint64_t r = rng.next();
            size_t sz = pickSize(r);
            bool isLong = ((r >> 16) % 100) < 10;
            void*& slot = isLong ? longLive[(r >> 24) & (longSlots - 1)] : shortLive[(r >> 24) & (shortSlots - 1)];

            uint64_t t0 = startMeasurement();
            ad.freePtr(slot);
            void* p = ad.alloc(sz);
            touchBlock(p, sz, i);
            uint64_t t1 = finishMeasurement();
            slot = p;
            if (t1 >= t0) {
                h.record(static_cast<int64_t>(t1 - t0));
            }
        }
        uint64_t wall1 = finishMeasurement();
        double sec = static_cast<double>(ticksToNanoseconds(wall1 - wall0)) * 1e-9;
        printRow("LOB Mixed Churn (300K ops)", k, h, (static_cast<double>(ops) / sec) * 1e-6);

        for (void* p : shortLive) {
            ad.freePtr(p);
        }
        for (void* p : longLive) {
            ad.freePtr(p);
        }
    }
}

void runHandoffCase(
    const std::string& label,
    AllocKind k,
    ThreadSavePool& pool,
    int producers,
    int consumers,
    size_t queueDepth,
    size_t payloadSize,
    size_t opsPerProducer) {
    AllocAdapter ad{k, &pool};

    std::vector<std::unique_ptr<MPMCRingBuffer<void*>>> queues;
    queues.reserve(static_cast<size_t>(consumers));
    for (int c = 0; c < consumers; ++c) {
        queues.push_back(std::make_unique<MPMCRingBuffer<void*>>(queueDepth));
    }

    const size_t totalOps = static_cast<size_t>(producers) * opsPerProducer;
    std::atomic<size_t> consumed{0};
    SmartBarrier barrier(producers + consumers);

    std::vector<HDRHistogram> allocHists;
    allocHists.reserve(static_cast<size_t>(producers));
    for (int p = 0; p < producers; ++p) {
        allocHists.emplace_back(1, 10'000'000'000LL, 3);
    }
    std::vector<HDRHistogram> freeHists;
    freeHists.reserve(static_cast<size_t>(consumers));
    for (int c = 0; c < consumers; ++c) {
        freeHists.emplace_back(1, 10'000'000'000LL, 3);
    }

    std::atomic<uint64_t> wallStart{0};
    std::atomic<uint64_t> wallEnd{0};
    std::vector<std::thread> threads;
    threads.reserve(static_cast<size_t>(producers + consumers));

    for (int p = 0; p < producers; ++p) {
        threads.emplace_back([&, p] {
            pinThreadToCore(p * 2);
            for (size_t w = 0; w < 256; ++w) {
                void* wp = ad.alloc(payloadSize);
                touchBlock(wp, payloadSize, w);
                ad.freePtr(wp);
            }
            Rng rng(static_cast<uint64_t>(p + 1) * uint64_t{99991});
            auto& h = allocHists[static_cast<size_t>(p)];
            barrier.arriveAndWait();
            if (p == 0) {
                wallStart.store(startMeasurement(), std::memory_order_release);
            }
            for (size_t i = 0; i < opsPerProducer; ++i) {
                uint64_t t0 = startMeasurement();
                void* ptr = ad.alloc(payloadSize);
                touchBlock(ptr, payloadSize, i);
                uint64_t t1 = finishMeasurement();
                if (t1 >= t0) {
                    h.record(static_cast<int64_t>(t1 - t0));
                }
                size_t target = (consumers == 1) ? 0 : static_cast<size_t>(rng.next() % static_cast<uint64_t>(consumers));
                while (!queues[target]->tryPush(ptr)) {
                    cpuPause();
                }
            }
        });
    }

    for (int c = 0; c < consumers; ++c) {
        threads.emplace_back([&, c] {
            pinThreadToCore(c * 2 + 1);
            auto& h = freeHists[static_cast<size_t>(c)];
            auto& q = *queues[static_cast<size_t>(c)];
            barrier.arriveAndWait();
            void* ptr = nullptr;
            while (true) {
                if (q.tryPop(ptr)) {
                    uint64_t t0 = startMeasurement();
                    uint64_t v = readBlock(ptr);
                    (void)v;
                    ad.freePtr(ptr);
                    uint64_t t1 = finishMeasurement();
                    if (t1 >= t0) {
                        h.record(static_cast<int64_t>(t1 - t0));
                    }
                    if (consumed.fetch_add(1, std::memory_order_acq_rel) + 1 == totalOps) {
                        wallEnd.store(finishMeasurement(), std::memory_order_release);
                        break;
                    }
                } else {
                    if (consumed.load(std::memory_order_acquire) >= totalOps) {
                        break;
                    }
                    cpuPause();
                }
            }
        });
    }

    for (auto& th : threads) {
        th.join();
    }

    HDRHistogram mergedAlloc(1, 10'000'000'000LL, 3);
    for (const auto& h : allocHists) {
        mergedAlloc.merge(h);
    }
    HDRHistogram mergedFree(1, 10'000'000'000LL, 3);
    for (const auto& h : freeHists) {
        mergedFree.merge(h);
    }

    uint64_t dt = wallEnd.load() > wallStart.load() ? (wallEnd.load() - wallStart.load()) : 1;
    double sec = static_cast<double>(ticksToNanoseconds(dt)) * 1e-9;
    double mops = (static_cast<double>(totalOps) / sec) * 1e-6;

    printRow(label + " [alloc]", k, mergedAlloc, mops);
    printRow(label + " [free ]", k, mergedFree, mops);
}

void runSection3(const std::vector<AllocKind>& kinds, ThreadSavePool& pool) {
    printHeader("3. Cross-Thread Handoff (Topologies x Depths x Payloads, ns & Mops/s)");
    struct Case {
        const char* name;
        int p;
        int c;
        size_t depth;
        size_t payload;
        size_t perProd;
    };
    const std::array<Case, 8> cases{{
        {"1P->1C d=16   64B", 1, 1, 16, 64, 150'000},
        {"1P->1C d=2048 64B", 1, 1, 2048, 64, 300'000},
        {"4P->1C d=2048 64B", 4, 1, 2048, 64, 100'000},
        {"1P->4C d=2048 64B", 1, 4, 2048, 64, 300'000},
        {"4P->4C d=16   64B", 4, 4, 16, 64, 80'000},
        {"4P->4C d=2048 64B", 4, 4, 2048, 64, 150'000},
        {"4P->4C d=2048 256B", 4, 4, 2048, 256, 100'000},
        {"4P->4C d=2048 1500B", 4, 4, 2048, 1500, 60'000},
    }};
    for (const auto& c : cases) {
        for (AllocKind k : kinds) {
            runHandoffCase(c.name, k, pool, c.p, c.c, c.depth, c.payload, c.perProd);
        }
    }
}

void runSection4(const std::vector<AllocKind>& kinds, ThreadSavePool& pool, double ghz) {
    printHeader("4. Open-Loop Micro-Bursts (250K/s base + 15x shock every 100ms, ns)");
    const uint64_t basePeriod = static_cast<uint64_t>(ghz * 4000.0);
    const uint64_t burstPeriod = static_cast<uint64_t>(ghz * 260.0);
    const uint64_t cycleTicks = static_cast<uint64_t>(ghz * 100'000'000.0);
    const uint64_t burstLenTicks = static_cast<uint64_t>(ghz * 3'000'000.0);
    constexpr size_t totalOps = 120'000;

    for (AllocKind k : kinds) {
        AllocAdapter ad{k, &pool};
        struct Msg {
            void* ptr;
            uint64_t scheduled;
        };
        SPSCRingBuffer<Msg> q(4096);
        SmartBarrier barrier(2);
        HDRHistogram h(1, 10'000'000'000LL, 3);

        std::thread consumer([&] {
            pinThreadToCore(2);
            Msg m{};
            for (size_t w = 0; w < 1024; ++w) {
                while (!q.tryPop(m)) {
                    cpuPause();
                }
                ad.freePtr(m.ptr);
            }
            barrier.arriveAndWait();
            for (size_t i = 0; i < totalOps; ++i) {
                while (!q.tryPop(m)) {
                    cpuPause();
                }
                uint64_t v = readBlock(m.ptr);
                (void)v;
                ad.freePtr(m.ptr);
                uint64_t done = finishMeasurement();
                if (done >= m.scheduled) {
                    h.record(static_cast<int64_t>(done - m.scheduled));
                }
            }
        });

        pinThreadToCore(0);
        for (size_t w = 0; w < 1024; ++w) {
            void* p = ad.alloc(128);
            touchBlock(p, 128, w);
            while (!q.tryPush(Msg{p, 0})) {
                cpuPause();
            }
        }
        barrier.arriveAndWait();
        uint64_t origin = startMeasurement();
        uint64_t scheduled = origin;
        for (size_t i = 0; i < totalOps; ++i) {
            uint64_t elapsed = scheduled - origin;
            bool inBurst = (elapsed % cycleTicks) < burstLenTicks;
            scheduled += inBurst ? burstPeriod : basePeriod;
            while (__rdtsc() < scheduled) {
            }
            void* p = ad.alloc(128);
            touchBlock(p, 128, i);
            while (!q.tryPush(Msg{p, scheduled})) {
                cpuPause();
            }
        }
        consumer.join();
        printRow("News Shock Open-Loop (1P->1C 128B)", k, h, 0.0);
    }
}

void runSection5(const std::vector<AllocKind>& kinds, ThreadSavePool& pool) {
    std::cout << "\n=== 5. dTLB & Huge Pages Pointer Chasing (128 MB working set, 2M x 64B random hops) ===\n";
    pinThreadToCore(0);
    constexpr size_t blockCount = 2'000'000;
    constexpr size_t hops = 4'000'000;

    for (AllocKind k : kinds) {
        AllocAdapter ad{k, &pool};
        std::vector<void**> nodes(blockCount, nullptr);
        for (size_t i = 0; i < blockCount; ++i) {
            nodes[i] = static_cast<void**>(ad.alloc(64));
        }

        Rng rng(2026);
        std::vector<size_t> perm(blockCount);
        for (size_t i = 0; i < blockCount; ++i) {
            perm[i] = i;
        }
        for (size_t i = blockCount - 1; i > 0; --i) {
            size_t j = static_cast<size_t>(rng.next() % i);
            std::swap(perm[i], perm[j]);
        }
        for (size_t i = 0; i < blockCount; ++i) {
            *nodes[perm[i]] = nodes[perm[(i + 1) % blockCount]];
        }

        void** cur = nodes[perm[0]];
        uint64_t t0 = startMeasurement();
        for (size_t i = 0; i < hops; ++i) {
            cur = static_cast<void**>(*cur);
        }
        uint64_t t1 = finishMeasurement();
        clobberPtr(cur);

        double totalNs = static_cast<double>(ticksToNanoseconds(t1 - t0));
        std::cout << std::left << std::setw(18) << allocName(k)
                  << " avg = " << std::fixed << std::setprecision(2) << (totalNs / static_cast<double>(hops)) << " ns/hop\n";

        for (void** p : nodes) {
            ad.freePtr(p);
        }
    }
}

void runSection6(const std::vector<AllocKind>& kinds, ThreadSavePool& pool) {
    printHeader("6. Medium / Huge Boundaries & Aligned (64B / 128B, ns)");
    pinThreadToCore(0);
    struct SizeCase {
        const char* name;
        size_t sz;
        size_t ops;
    };
    const std::array<SizeCase, 6> sizeCases{{
        {"Medium 8 KiB", 8192, 40'000},
        {"Medium 64 KiB", 65536, 20'000},
        {"Medium 256 KiB", 262144, 10'000},
        {"Medium 512 KiB", 524288, 5'000},
        {"Huge 1 MiB", 1'048'576, 500},
        {"Huge 4 MiB", 4'194'304, 200},
    }};

    for (const auto& c : sizeCases) {
        for (AllocKind k : kinds) {
            AllocAdapter ad{k, &pool};
            for (size_t w = 0; w < 8; ++w) {
                void* p = ad.alloc(c.sz);
                touchBlock(p, c.sz, w);
                ad.freePtr(p);
            }
            HDRHistogram h(1, 10'000'000'000LL, 3);
            uint64_t wall0 = startMeasurement();
            for (size_t i = 0; i < c.ops; ++i) {
                uint64_t t0 = startMeasurement();
                void* p = ad.alloc(c.sz);
                touchBlock(p, c.sz, i);
                ad.freePtr(p);
                uint64_t t1 = finishMeasurement();
                if (t1 >= t0) {
                    h.record(static_cast<int64_t>(t1 - t0));
                }
            }
            uint64_t wall1 = finishMeasurement();
            double sec = static_cast<double>(ticksToNanoseconds(wall1 - wall0)) * 1e-9;
            printRow(c.name, k, h, (static_cast<double>(c.ops) / sec) * 1e-6);
        }
    }

    for (size_t align : {size_t{64}, size_t{128}}) {
        for (AllocKind k : kinds) {
            AllocAdapter ad{k, &pool};
            constexpr size_t ops = 100'000;
            for (size_t w = 0; w < 64; ++w) {
                void* p = ad.allocAligned(align, align);
                touchBlock(p, align, w);
                ad.freePtr(p);
            }
            HDRHistogram h(1, 10'000'000'000LL, 3);
            uint64_t wall0 = startMeasurement();
            for (size_t i = 0; i < ops; ++i) {
                uint64_t t0 = startMeasurement();
                void* p = ad.allocAligned(align, align);
                touchBlock(p, align, i);
                ad.freePtr(p);
                uint64_t t1 = finishMeasurement();
                if (t1 >= t0) {
                    h.record(static_cast<int64_t>(t1 - t0));
                }
            }
            uint64_t wall1 = finishMeasurement();
            double sec = static_cast<double>(ticksToNanoseconds(wall1 - wall0)) * 1e-9;
            printRow("Aligned " + std::to_string(align) + "B", k, h, (static_cast<double>(ops) / sec) * 1e-6);
        }
    }
}

void runSection7(const std::vector<AllocKind>& kinds, ThreadSavePool& pool) {
    std::cout << "\n=== 7. Thread Churn / Abandoned Waves (6 threads x 100 waves, larson-style) ===\n";
    constexpr int waves = 100;
    constexpr int threadsPerWave = 6;
    constexpr size_t blocksPerThread = 256;

    for (AllocKind k : kinds) {
        AllocAdapter ad{k, &pool};
        size_t rssBefore = getVmRssBytes();
        HDRHistogram h(1, 10'000'000'000LL, 3);
        std::vector<void*> carryOver;

        for (int w = 0; w < waves; ++w) {
            std::vector<std::vector<void*>> nextCarry(static_cast<size_t>(threadsPerWave));
            std::vector<HDRHistogram> thHists;
            thHists.reserve(static_cast<size_t>(threadsPerWave));
            for (int t = 0; t < threadsPerWave; ++t) {
                thHists.emplace_back(1, 10'000'000'000LL, 3);
            }

            std::vector<std::thread> threads;
            for (int t = 0; t < threadsPerWave; ++t) {
                threads.emplace_back([&, t] {
                    auto& out = nextCarry[static_cast<size_t>(t)];
                    out.reserve(blocksPerThread / 2);
                    auto& lh = thHists[static_cast<size_t>(t)];
                    for (size_t i = 0; i < blocksPerThread; ++i) {
                        size_t sz = SIZE_CLASSES[(static_cast<size_t>(t) * 5 + i) % 12];
                        uint64_t t0 = startMeasurement();
                        void* p = ad.alloc(sz);
                        touchBlock(p, sz, i);
                        uint64_t t1 = finishMeasurement();
                        if (t1 >= t0) {
                            lh.record(static_cast<int64_t>(t1 - t0));
                        }
                        if (i % 2 == 0) {
                            ad.freePtr(p);
                        } else {
                            out.push_back(p);
                        }
                    }
                });
            }
            for (auto& th : threads) {
                th.join();
            }
            if (!carryOver.empty()) {
                std::thread cleaner([&] {
                    for (void* p : carryOver) {
                        ad.freePtr(p);
                    }
                });
                cleaner.join();
            }
            for (const auto& lh : thHists) {
                h.merge(lh);
            }
            carryOver.clear();
            for (auto& v : nextCarry) {
                carryOver.insert(carryOver.end(), v.begin(), v.end());
            }
        }

        std::thread finalClean([&] {
            for (void* p : carryOver) {
                ad.freePtr(p);
            }
        });
        finalClean.join();

        size_t rssPeak = getVmRssBytes();
        ad.trim();
        size_t rssTrim = getVmRssBytes();
        std::cout << std::left << std::setw(16) << allocName(k)
                  << " p50=" << ticksToNanoseconds(static_cast<uint64_t>(h.percentile(50.0))) << "ns"
                  << " p99=" << ticksToNanoseconds(static_cast<uint64_t>(h.percentile(99.0))) << "ns"
                  << " p99.9=" << ticksToNanoseconds(static_cast<uint64_t>(h.percentile(99.9))) << "ns"
                  << " | RSS before=" << (rssBefore >> 20) << "MB"
                  << " peak=" << (rssPeak >> 20) << "MB"
                  << " afterTrim=" << (rssTrim >> 20) << "MB\n";
    }
}

void runSection8(const std::vector<AllocKind>& kinds, ThreadSavePool& pool) {
    std::cout << "\n=== 8. Fragmentation / Swiss-Cheese Blowup (200 MB -> free 95% -> refill 200 MB) ===\n";
    pinThreadToCore(0);
    constexpr size_t targetBytes = 200ULL * 1024ULL * 1024ULL;
    static constexpr std::array<size_t, 6> sizes{64, 128, 256, 512, 1024, 4096};

    for (AllocKind k : kinds) {
        AllocAdapter ad{k, &pool};
        ad.trim();
        size_t rssBase = getVmRssBytes();

        struct Entry {
            void* ptr;
            size_t sz;
        };
        std::vector<Entry> live;
        live.reserve(1'000'000);
        Rng rng(777);

        size_t liveBytes = 0;
        while (liveBytes < targetBytes) {
            size_t sz = sizes[rng.next() % sizes.size()];
            void* p = ad.alloc(sz);
            touchBlock(p, sz, liveBytes);
            live.push_back(Entry{p, sz});
            liveBytes += sz;
        }

        std::vector<Entry> survivors;
        survivors.reserve(live.size() / 16);
        for (size_t i = 0; i < live.size(); ++i) {
            if ((i % 20) == 0) {
                survivors.push_back(live[i]);
            } else {
                ad.freePtr(live[i].ptr);
                liveBytes -= live[i].sz;
            }
        }
        live.swap(survivors);

        size_t rssSwiss = getVmRssBytes();
        while (liveBytes < targetBytes) {
            size_t sz = sizes[rng.next() % sizes.size()];
            void* p = ad.alloc(sz);
            touchBlock(p, sz, liveBytes);
            live.push_back(Entry{p, sz});
            liveBytes += sz;
        }

        size_t rssRefill = getVmRssBytes();
        ad.trim();
        size_t rssAfterTrim = getVmRssBytes();

        double ratioRefill = static_cast<double>(rssRefill > rssBase ? rssRefill - rssBase : rssRefill) / static_cast<double>(liveBytes);
        double ratioTrim = static_cast<double>(rssAfterTrim > rssBase ? rssAfterTrim - rssBase : rssAfterTrim) / static_cast<double>(liveBytes);

        std::cout << std::left << std::setw(16) << allocName(k)
                  << " live=" << (liveBytes >> 20) << "MB"
                  << " deltaRSS_swiss=" << ((rssSwiss > rssBase ? rssSwiss - rssBase : 0) >> 20) << "MB"
                  << " deltaRSS_refill=" << ((rssRefill > rssBase ? rssRefill - rssBase : 0) >> 20) << "MB"
                  << " ratio=" << std::fixed << std::setprecision(2) << ratioRefill << "x"
                  << " afterTrim=" << ratioTrim << "x\n";

        for (const auto& e : live) {
            ad.freePtr(e.ptr);
        }
        ad.trim();
    }
}

}

int main(int argc, char** argv) {
    int onlySection = 0;
    std::vector<AllocKind> kinds{AllocKind::glibcMalloc, AllocKind::miMalloc, AllocKind::tachyonPool};

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.rfind("--section=", 0) == 0) {
            onlySection = std::stoi(arg.substr(10));
        } else if (arg == "--alloc=malloc") {
            kinds = {AllocKind::glibcMalloc};
        } else if (arg == "--alloc=mimalloc") {
            kinds = {AllocKind::miMalloc};
        } else if (arg == "--alloc=pool") {
            kinds = {AllocKind::tachyonPool};
        }
    }

    double ghz = calibrate(5);
    std::cout << "Calibrated TSC: " << std::fixed << std::setprecision(3) << ghz << " GHz\n";

    static ThreadSavePool pool;

    if (onlySection == 0 || onlySection == 1) runSection1(kinds, pool);
    if (onlySection == 0 || onlySection == 2) runSection2(kinds, pool);
    if (onlySection == 0 || onlySection == 3) runSection3(kinds, pool);
    if (onlySection == 0 || onlySection == 4) runSection4(kinds, pool, ghz);
    if (onlySection == 0 || onlySection == 5) runSection5(kinds, pool);
    if (onlySection == 0 || onlySection == 6) runSection6(kinds, pool);
    if (onlySection == 0 || onlySection == 7) runSection7(kinds, pool);
    if (onlySection == 0 || onlySection == 8) runSection8(kinds, pool);

    return 0;
}
