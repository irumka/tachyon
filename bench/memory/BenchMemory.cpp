#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include <unistd.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#include <benchmark/benchmark.h>

#include "../include/tachyon/memory/PoolAllocator.hpp"
#include "../include/tachyon/memory/Arena.hpp"
#include "../include/tachyon/memory/MultiPool.hpp"
#include "../include/tachyon/memory/ObjectPool.hpp"

constexpr size_t block_size = 64;
constexpr size_t multipool_classes = 9;

constexpr size_t batch_l1 = 256;
constexpr size_t batch_l2 = 4096;
constexpr size_t batch_l3 = 131072;
constexpr size_t batch_ram = 2097152;

constexpr size_t mixed_count = 4096;
constexpr size_t cold_blocks_64m = 1048576;
constexpr size_t cold_blocks_128m = 2097152;

struct Block64 {
    std::uint8_t bytes[block_size];
};

static inline void touchByte(void* ptr, std::uint8_t val = 0x5A) noexcept {
    auto* byte_ptr = static_cast<std::uint8_t*>(ptr);
    byte_ptr[0] = val;
    benchmark::DoNotOptimize(ptr);
    benchmark::DoNotOptimize(byte_ptr[0]);
}

static size_t estimateMultiPoolBytes(size_t alloc_count, size_t cap) noexcept {
    size_t sum_frames = 16ULL * ((1ULL << alloc_count) - 1ULL);
    return sum_frames * cap;
}

static size_t getAvailableRamBytes() {
    std::ifstream meminfo("/proc/meminfo");
    if (meminfo.is_open()) {
        std::string key;
        size_t value_kb = 0;
        std::string unit;
        while (meminfo >> key >> value_kb >> unit) {
            if (key == "MemAvailable:") {
                return value_kb * 1024ULL;
            }
        }
    }
    long pages = sysconf(_SC_AVPHYS_PAGES);
    long page_size = sysconf(_SC_PAGESIZE);
    if (pages > 0 && page_size > 0) {
        return static_cast<size_t>(pages) * static_cast<size_t>(page_size);
    }
    return std::numeric_limits<size_t>::max();
}

static bool hasEnoughRam(size_t required_bytes) {
    size_t avail = getAvailableRamBytes();
    return required_bytes < (avail / 4) * 3;
}

static std::vector<size_t> makeMixedSizes(size_t count, std::uint64_t seed = 1337) {
    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<size_t> dist(16, 4096);
    std::vector<size_t> sizes(count);
    for (size_t i = 0; i < count; i++) {
        sizes[i] = dist(rng);
    }
    return sizes;
}

static std::vector<size_t> makeShuffledIndices(size_t count, std::uint64_t seed = 42) {
    std::vector<size_t> idx(count);
    std::iota(idx.begin(), idx.end(), 0);
    std::mt19937_64 rng(seed);
    std::shuffle(idx.begin(), idx.end(), rng);
    return idx;
}

static void BM_G1_PingPong_PoolAllocator(benchmark::State& state) {
    PoolAllocator pool(block_size, 64, block_size);
    if (!pool.isValid()) {
        state.SkipWithError("PoolAllocator init failed");
        return;
    }

    void* warm = pool.allocate();
    touchByte(warm, 1);
    pool.deallocate(warm);

    for (auto _ : state) {
        void* p = pool.allocate();
        touchByte(p, 0x5A);
        pool.deallocate(p);
    }
    state.SetItemsProcessed(state.iterations());
}

static void BM_G1_PingPong_ObjectPool(benchmark::State& state) {
    ObjectPool<Block64> pool(64);
    Block64 proto{};
    proto.bytes[0] = 0x5A;

    Block64* warm = pool.create(proto);
    if (warm == nullptr) {
        state.SkipWithError("ObjectPool init failed");
        return;
    }
    touchByte(warm, 1);
    pool.destroy(warm);

    for (auto _ : state) {
        Block64* p = pool.create(proto);
        touchByte(p, 0x5A);
        pool.destroy(p);
    }
    state.SetItemsProcessed(state.iterations());
}

static void BM_G1_PingPong_Arena(benchmark::State& state) {
    Arena arena(4096);
    if (arena.getCap() == 0) {
        state.SkipWithError("Arena init failed");
        return;
    }

    void* warm = arena.Allocate(block_size);
    touchByte(warm, 1);
    arena.Reset();

    for (auto _ : state) {
        void* p = arena.Allocate(block_size);
        touchByte(p, 0x5A);
        arena.Reset();
    }
    state.SetItemsProcessed(state.iterations());
}

static void BM_G1_PingPong_MultiPool(benchmark::State& state) {
    MultiPool pool(multipool_classes, 64);

    void* warm = pool.allocate(block_size);
    if (warm == nullptr) {
        state.SkipWithError("MultiPool init failed");
        return;
    }
    touchByte(warm, 1);
    pool.deallocate(warm);

    for (auto _ : state) {
        void* p = pool.allocate(block_size);
        touchByte(p, 0x5A);
        pool.deallocate(p);
    }
    state.SetItemsProcessed(state.iterations());
}

static void BM_G1_PingPong_Malloc(benchmark::State& state) {
    void* warm = std::malloc(block_size);
    touchByte(warm, 1);
    std::free(warm);

    for (auto _ : state) {
        void* p = std::malloc(block_size);
        touchByte(p, 0x5A);
        std::free(p);
    }
    state.SetItemsProcessed(state.iterations());
}

static void BM_G1_PingPong_NewDelete(benchmark::State& state) {
    auto* warm = new Block64;
    touchByte(warm, 1);
    delete warm;

    for (auto _ : state) {
        auto* p = new Block64;
        touchByte(p, 0x5A);
        delete p;
    }
    state.SetItemsProcessed(state.iterations());
}

static void BM_G2_Batch_PoolAllocator(benchmark::State& state) {
    size_t n = static_cast<size_t>(state.range(0));
    PoolAllocator pool(block_size, n, block_size);
    if (!pool.isValid()) {
        state.SkipWithError("PoolAllocator mmap failed");
        return;
    }

    std::vector<void*> ptrs(n);

    for (size_t i = 0; i < n; i++) {
        void* p = pool.allocate();
        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < n; i++) {
        pool.deallocate(ptrs[i]);
    }

    for (auto _ : state) {
        for (size_t i = 0; i < n; i++) {
            void* p = pool.allocate();
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < n; i++) {
            pool.deallocate(ptrs[i]);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G2_Batch_ObjectPool(benchmark::State& state) {
    size_t n = static_cast<size_t>(state.range(0));
    ObjectPool<Block64> pool(n);
    std::vector<Block64*> ptrs(n);
    Block64 proto{};
    proto.bytes[0] = 0x5A;

    for (size_t i = 0; i < n; i++) {
        Block64* p = pool.create(proto);
        if (p == nullptr) {
            state.SkipWithError("ObjectPool allocation failed");
            return;
        }
        p->bytes[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < n; i++) {
        pool.destroy(ptrs[i]);
    }

    for (auto _ : state) {
        for (size_t i = 0; i < n; i++) {
            Block64* p = pool.create(proto);
            p->bytes[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < n; i++) {
            pool.destroy(ptrs[i]);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G2_Batch_Arena(benchmark::State& state) {
    size_t n = static_cast<size_t>(state.range(0));
    Arena arena(n * block_size);
    if (arena.getCap() == 0) {
        state.SkipWithError("Arena mmap failed");
        return;
    }

    std::vector<void*> ptrs(n);

    for (size_t i = 0; i < n; i++) {
        void* p = arena.Allocate(block_size);
        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    arena.Reset();

    for (auto _ : state) {
        for (size_t i = 0; i < n; i++) {
            void* p = arena.Allocate(block_size);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        arena.Reset();
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G2_Batch_MultiPool(benchmark::State& state) {
    size_t n = static_cast<size_t>(state.range(0));
    size_t required = estimateMultiPoolBytes(multipool_classes, n);
    if (!hasEnoughRam(required)) {
        state.SkipWithError("Insufficient RAM for MultiPool(9, N)");
        return;
    }

    MultiPool pool(multipool_classes, n);
    std::vector<void*> ptrs(n);

    for (size_t i = 0; i < n; i++) {
        void* p = pool.allocate(block_size);
        if (p == nullptr) {
            state.SkipWithError("MultiPool allocation failed");
            return;
        }
        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < n; i++) {
        pool.deallocate(ptrs[i]);
    }

    for (auto _ : state) {
        for (size_t i = 0; i < n; i++) {
            void* p = pool.allocate(block_size);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < n; i++) {
            pool.deallocate(ptrs[i]);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G2_Batch_Malloc(benchmark::State& state) {
    size_t n = static_cast<size_t>(state.range(0));
    std::vector<void*> ptrs(n);

    for (size_t i = 0; i < n; i++) {
        void* p = std::malloc(block_size);
        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < n; i++) {
        std::free(ptrs[i]);
    }

    for (auto _ : state) {
        for (size_t i = 0; i < n; i++) {
            void* p = std::malloc(block_size);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < n; i++) {
            std::free(ptrs[i]);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G2_Batch_NewDelete(benchmark::State& state) {
    size_t n = static_cast<size_t>(state.range(0));
    std::vector<Block64*> ptrs(n);

    for (size_t i = 0; i < n; i++) {
        auto* p = new Block64;
        p->bytes[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < n; i++) {
        delete ptrs[i];
    }

    for (auto _ : state) {
        for (size_t i = 0; i < n; i++) {
            auto* p = new Block64;
            p->bytes[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < n; i++) {
            delete ptrs[i];
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G2_RAM_RandomFree_PoolAllocator(benchmark::State& state) {
    size_t n = batch_ram;
    PoolAllocator pool(block_size, n, block_size);
    if (!pool.isValid()) {
        state.SkipWithError("PoolAllocator mmap failed");
        return;
    }

    std::vector<size_t> free_order = makeShuffledIndices(n, 42);
    std::vector<void*> ptrs(n);

    for (size_t i = 0; i < n; i++) {
        void* p = pool.allocate();
        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < n; i++) {
        pool.deallocate(ptrs[free_order[i]]);
    }

    for (auto _ : state) {
        for (size_t i = 0; i < n; i++) {
            void* p = pool.allocate();
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < n; i++) {
            pool.deallocate(ptrs[free_order[i]]);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G2_RAM_RandomFree_Malloc(benchmark::State& state) {
    size_t n = batch_ram;
    std::vector<size_t> free_order = makeShuffledIndices(n, 42);
    std::vector<void*> ptrs(n);

    for (size_t i = 0; i < n; i++) {
        void* p = std::malloc(block_size);
        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < n; i++) {
        std::free(ptrs[free_order[i]]);
    }

    for (auto _ : state) {
        for (size_t i = 0; i < n; i++) {
            void* p = std::malloc(block_size);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < n; i++) {
            std::free(ptrs[free_order[i]]);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G3_MixedSizes_MultiPool(benchmark::State& state) {
    std::vector<size_t> sizes = makeMixedSizes(mixed_count, 1337);
    MultiPool pool(multipool_classes, mixed_count);
    std::vector<void*> ptrs(mixed_count);

    for (size_t i = 0; i < mixed_count; i++) {
        void* p = pool.allocate(sizes[i]);
        if (p == nullptr) {
            state.SkipWithError("MultiPool mixed allocation failed");
            return;
        }
        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < mixed_count; i++) {
        pool.deallocate(ptrs[i]);
    }

    for (auto _ : state) {
        for (size_t i = 0; i < mixed_count; i++) {
            void* p = pool.allocate(sizes[i]);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < mixed_count; i++) {
            pool.deallocate(ptrs[i]);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(mixed_count));
}

static void BM_G3_MixedSizes_Malloc(benchmark::State& state) {
    std::vector<size_t> sizes = makeMixedSizes(mixed_count, 1337);
    std::vector<void*> ptrs(mixed_count);

    for (size_t i = 0; i < mixed_count; i++) {
        void* p = std::malloc(sizes[i]);
        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < mixed_count; i++) {
        std::free(ptrs[i]);
    }

    for (auto _ : state) {
        for (size_t i = 0; i < mixed_count; i++) {
            void* p = std::malloc(sizes[i]);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < mixed_count; i++) {
            std::free(ptrs[i]);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(mixed_count));
}

static void BM_G3_MixedSizes_RandomFree_MultiPool(benchmark::State& state) {
    std::vector<size_t> sizes = makeMixedSizes(mixed_count, 1337);
    std::vector<size_t> free_order = makeShuffledIndices(mixed_count, 99);
    MultiPool pool(multipool_classes, mixed_count);
    std::vector<void*> ptrs(mixed_count);

    for (size_t i = 0; i < mixed_count; i++) {
        void* p = pool.allocate(sizes[i]);
        if (p == nullptr) {
            state.SkipWithError("MultiPool mixed allocation failed");
            return;
        }
        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < mixed_count; i++) {
        pool.deallocate(ptrs[free_order[i]]);
    }

    for (auto _ : state) {
        for (size_t i = 0; i < mixed_count; i++) {
            void* p = pool.allocate(sizes[i]);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < mixed_count; i++) {
            pool.deallocate(ptrs[free_order[i]]);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(mixed_count));
}

static void BM_G3_MixedSizes_RandomFree_Malloc(benchmark::State& state) {
    std::vector<size_t> sizes = makeMixedSizes(mixed_count, 1337);
    std::vector<size_t> free_order = makeShuffledIndices(mixed_count, 99);
    std::vector<void*> ptrs(mixed_count);

    for (size_t i = 0; i < mixed_count; i++) {
        void* p = std::malloc(sizes[i]);
        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
        ptrs[i] = p;
    }
    for (size_t i = 0; i < mixed_count; i++) {
        std::free(ptrs[free_order[i]]);
    }

    for (auto _ : state) {
        for (size_t i = 0; i < mixed_count; i++) {
            void* p = std::malloc(sizes[i]);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < mixed_count; i++) {
            std::free(ptrs[free_order[i]]);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(mixed_count));
}

static void BM_G4_ColdStart_PoolAllocator(benchmark::State& state) {
    size_t n = static_cast<size_t>(state.range(0));

    for (auto _ : state) {
        PoolAllocator pool(block_size, n, block_size);
        if (!pool.isValid()) {
            state.SkipWithError("PoolAllocator mmap failed");
            break;
        }
        for (size_t i = 0; i < n; i++) {
            void* p = pool.allocate();
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G4_ColdStart_Arena(benchmark::State& state) {
    size_t n = static_cast<size_t>(state.range(0));

    for (auto _ : state) {
        Arena arena(n * block_size);
        if (arena.getCap() == 0) {
            state.SkipWithError("Arena mmap failed");
            break;
        }
        for (size_t i = 0; i < n; i++) {
            void* p = arena.Allocate(block_size);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
        }
        benchmark::ClobberMemory();
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G4_ColdStart_Malloc(benchmark::State& state) {
    size_t n = static_cast<size_t>(state.range(0));
    std::vector<void*> ptrs(n);

    for (auto _ : state) {
        for (size_t i = 0; i < n; i++) {
            void* p = std::malloc(block_size);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < n; i++) {
            std::free(ptrs[i]);
        }
        benchmark::ClobberMemory();

#ifdef __GLIBC__
        state.PauseTiming();
        malloc_trim(0);
        state.ResumeTiming();
#endif
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

static void BM_G4_ColdStart_NewDelete(benchmark::State& state) {
    size_t n = static_cast<size_t>(state.range(0));
    std::vector<Block64*> ptrs(n);

    for (auto _ : state) {
        for (size_t i = 0; i < n; i++) {
            auto* p = new Block64;
            p->bytes[0] = static_cast<std::uint8_t>(i);
            benchmark::DoNotOptimize(p);
            ptrs[i] = p;
        }
        for (size_t i = 0; i < n; i++) {
            delete ptrs[i];
        }
        benchmark::ClobberMemory();

#ifdef __GLIBC__
        state.PauseTiming();
        malloc_trim(0);
        state.ResumeTiming();
#endif
    }

    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(n));
}

struct LatencyRow {
    std::string name;
    double p50 = 0.0;
    double p99 = 0.0;
    double p999 = 0.0;
    double max = 0.0;
    bool skipped = false;
    std::string skip_reason;
};

static double getPercentile(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) {
        return 0.0;
    }
    double pos = (p / 100.0) * static_cast<double>(sorted.size() - 1);
    size_t lo = static_cast<size_t>(pos);
    size_t hi = std::min(lo + 1, sorted.size() - 1);
    double frac = pos - static_cast<double>(lo);
    return sorted[lo] + frac * (sorted[hi] - sorted[lo]);
}

template <typename Fn>
static LatencyRow measureBatchLatency(
    const std::string& name,
    size_t warmup_iters,
    size_t sample_count,
    size_t ops_per_batch,
    Fn&& batch_fn)
{
    for (size_t i = 0; i < warmup_iters; i++) {
        batch_fn();
    }

    std::vector<double> samples;
    samples.reserve(sample_count);

    double inv_ops = 1.0 / static_cast<double>(ops_per_batch);

    for (size_t i = 0; i < sample_count; i++) {
        auto t0 = std::chrono::steady_clock::now();
        batch_fn();
        auto t1 = std::chrono::steady_clock::now();
        double ns = static_cast<double>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());
        samples.push_back(ns * inv_ops);
    }

    std::sort(samples.begin(), samples.end());

    LatencyRow row;
    row.name = name;
    row.p50 = getPercentile(samples, 50.0);
    row.p99 = getPercentile(samples, 99.0);
    row.p999 = getPercentile(samples, 99.9);
    row.max = samples.back();
    return row;
}

static void printLatencyTable(const std::string& title, const std::vector<LatencyRow>& rows) {
    std::cout << "\n=== " << title << " ===\n";
    std::cout << std::left << std::setw(22) << "Allocator"
              << std::right << std::setw(12) << "p50 (ns)"
              << std::setw(12) << "p99 (ns)"
              << std::setw(13) << "p99.9 (ns)"
              << std::setw(14) << "max (ns)"
              << '\n';
    std::cout << std::string(73, '-') << '\n';

    std::cout << std::fixed << std::setprecision(2);
    for (size_t i = 0; i < rows.size(); i++) {
        const LatencyRow& r = rows[i];
        std::cout << std::left << std::setw(22) << r.name;
        if (r.skipped) {
            std::cout << "SKIPPED (" << r.skip_reason << ")\n";
        } else {
            std::cout << std::right
                      << std::setw(12) << r.p50
                      << std::setw(12) << r.p99
                      << std::setw(13) << r.p999
                      << std::setw(14) << r.max
                      << '\n';
        }
    }
}

static void runFixedSizeLatencySuite(
    const std::string& label,
    size_t working_set_blocks,
    size_t batch_size,
    size_t warmup_samples,
    size_t measure_samples)
{
    std::vector<LatencyRow> rows;

    {
        PoolAllocator pool(block_size, working_set_blocks, block_size);
        if (!pool.isValid()) {
            rows.push_back({"PoolAllocator", 0, 0, 0, 0, true, "mmap failed"});
        } else {
            std::vector<void*> ptrs(working_set_blocks);
            for (size_t i = 0; i < working_set_blocks; i++) {
                void* p = pool.allocate();
                static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
                ptrs[i] = p;
            }
            size_t offset = 0;
            rows.push_back(measureBatchLatency(
                "PoolAllocator", warmup_samples, measure_samples, batch_size, [&]() {
                    for (size_t j = 0; j < batch_size; j++) {
                        pool.deallocate(ptrs[offset + j]);
                    }
                    for (size_t j = 0; j < batch_size; j++) {
                        void* p = pool.allocate();
                        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(j);
                        benchmark::DoNotOptimize(p);
                        ptrs[offset + j] = p;
                    }
                    offset += batch_size;
                    if (offset == working_set_blocks) {
                        offset = 0;
                    }
                }));
        }
    }

    {
        Arena arena(working_set_blocks * block_size);
        if (arena.getCap() == 0) {
            rows.push_back({"Arena", 0, 0, 0, 0, true, "mmap failed"});
        } else {
            size_t offset = 0;
            rows.push_back(measureBatchLatency(
                "Arena", warmup_samples, measure_samples, batch_size, [&]() {
                    if (offset == working_set_blocks) {
                        arena.Reset();
                        offset = 0;
                    }
                    for (size_t j = 0; j < batch_size; j++) {
                        void* p = arena.Allocate(block_size);
                        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(j);
                        benchmark::DoNotOptimize(p);
                    }
                    offset += batch_size;
                }));
        }
    }

    {
        size_t required = estimateMultiPoolBytes(multipool_classes, working_set_blocks);
        if (!hasEnoughRam(required)) {
            rows.push_back({"MultiPool", 0, 0, 0, 0, true, "insufficient RAM for 9 classes"});
        } else {
            MultiPool pool(multipool_classes, working_set_blocks);
            std::vector<void*> ptrs(working_set_blocks);
            bool ok = true;
            for (size_t i = 0; i < working_set_blocks; i++) {
                void* p = pool.allocate(block_size);
                if (p == nullptr) {
                    ok = false;
                    break;
                }
                static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
                ptrs[i] = p;
            }
            if (!ok) {
                rows.push_back({"MultiPool", 0, 0, 0, 0, true, "allocation failed"});
            } else {
                size_t offset = 0;
                rows.push_back(measureBatchLatency(
                    "MultiPool", warmup_samples, measure_samples, batch_size, [&]() {
                        for (size_t j = 0; j < batch_size; j++) {
                            pool.deallocate(ptrs[offset + j]);
                        }
                        for (size_t j = 0; j < batch_size; j++) {
                            void* p = pool.allocate(block_size);
                            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(j);
                            benchmark::DoNotOptimize(p);
                            ptrs[offset + j] = p;
                        }
                        offset += batch_size;
                        if (offset == working_set_blocks) {
                            offset = 0;
                        }
                    }));
            }
        }
    }

    {
        std::vector<void*> ptrs(working_set_blocks);
        for (size_t i = 0; i < working_set_blocks; i++) {
            void* p = std::malloc(block_size);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            ptrs[i] = p;
        }
        size_t offset = 0;
        rows.push_back(measureBatchLatency(
            "malloc/free", warmup_samples, measure_samples, batch_size, [&]() {
                for (size_t j = 0; j < batch_size; j++) {
                    std::free(ptrs[offset + j]);
                }
                for (size_t j = 0; j < batch_size; j++) {
                    void* p = std::malloc(block_size);
                    static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(j);
                    benchmark::DoNotOptimize(p);
                    ptrs[offset + j] = p;
                }
                offset += batch_size;
                if (offset == working_set_blocks) {
                    offset = 0;
                }
            }));
        for (size_t i = 0; i < working_set_blocks; i++) {
            std::free(ptrs[i]);
        }
    }

    {
        std::vector<Block64*> ptrs(working_set_blocks);
        for (size_t i = 0; i < working_set_blocks; i++) {
            auto* p = new Block64;
            p->bytes[0] = static_cast<std::uint8_t>(i);
            ptrs[i] = p;
        }
        size_t offset = 0;
        rows.push_back(measureBatchLatency(
            "new/delete", warmup_samples, measure_samples, batch_size, [&]() {
                for (size_t j = 0; j < batch_size; j++) {
                    delete ptrs[offset + j];
                }
                for (size_t j = 0; j < batch_size; j++) {
                    auto* p = new Block64;
                    p->bytes[0] = static_cast<std::uint8_t>(j);
                    benchmark::DoNotOptimize(p);
                    ptrs[offset + j] = p;
                }
                offset += batch_size;
                if (offset == working_set_blocks) {
                    offset = 0;
                }
            }));
        for (size_t i = 0; i < working_set_blocks; i++) {
            delete ptrs[i];
        }
    }

    printLatencyTable(label, rows);
}

static void runMixedSizesLatencySuite(
    size_t batch_size,
    size_t warmup_samples,
    size_t measure_samples)
{
    std::vector<size_t> sizes = makeMixedSizes(mixed_count, 1337);
    std::vector<LatencyRow> rows;

    {
        MultiPool pool(multipool_classes, mixed_count);
        std::vector<void*> ptrs(mixed_count);
        bool ok = true;
        for (size_t i = 0; i < mixed_count; i++) {
            void* p = pool.allocate(sizes[i]);
            if (p == nullptr) {
                ok = false;
                break;
            }
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            ptrs[i] = p;
        }
        if (!ok) {
            rows.push_back({"MultiPool", 0, 0, 0, 0, true, "allocation failed"});
        } else {
            size_t offset = 0;
            rows.push_back(measureBatchLatency(
                "MultiPool", warmup_samples, measure_samples, batch_size, [&]() {
                    for (size_t j = 0; j < batch_size; j++) {
                        pool.deallocate(ptrs[offset + j]);
                    }
                    for (size_t j = 0; j < batch_size; j++) {
                        void* p = pool.allocate(sizes[offset + j]);
                        static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(j);
                        benchmark::DoNotOptimize(p);
                        ptrs[offset + j] = p;
                    }
                    offset += batch_size;
                    if (offset == mixed_count) {
                        offset = 0;
                    }
                }));
        }
    }

    {
        std::vector<void*> ptrs(mixed_count);
        for (size_t i = 0; i < mixed_count; i++) {
            void* p = std::malloc(sizes[i]);
            static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(i);
            ptrs[i] = p;
        }
        size_t offset = 0;
        rows.push_back(measureBatchLatency(
            "malloc/free", warmup_samples, measure_samples, batch_size, [&]() {
                for (size_t j = 0; j < batch_size; j++) {
                    std::free(ptrs[offset + j]);
                }
                for (size_t j = 0; j < batch_size; j++) {
                    void* p = std::malloc(sizes[offset + j]);
                    static_cast<std::uint8_t*>(p)[0] = static_cast<std::uint8_t>(j);
                    benchmark::DoNotOptimize(p);
                    ptrs[offset + j] = p;
                }
                offset += batch_size;
                if (offset == mixed_count) {
                    offset = 0;
                }
            }));
        for (size_t i = 0; i < mixed_count; i++) {
            std::free(ptrs[i]);
        }
    }

    printLatencyTable("Tail Latency: Mixed Sizes 16..4096 B (N=4096, batch=256)", rows);
}

static void runLatencyBenchmarks() {
    constexpr size_t batch_size = 256;
    constexpr size_t warmup_samples = 3000;
    constexpr size_t measure_samples = 20000;

    std::cout << "\n=========================================================================\n";
    std::cout << " Group 5: Tail Latency Percentiles (batch=" << batch_size
              << ", warmup=" << warmup_samples
              << ", samples=" << measure_samples << ")\n";
    std::cout << "=========================================================================\n";

    runFixedSizeLatencySuite(
        "Tail Latency: Warm L2 (~256 KiB, N=4096, batch=256)",
        batch_l2, batch_size, warmup_samples, measure_samples);

    runFixedSizeLatencySuite(
        "Tail Latency: L3 (~8 MiB, N=131072, batch=256)",
        batch_l3, batch_size, warmup_samples, measure_samples);

    runFixedSizeLatencySuite(
        "Tail Latency: RAM (~128 MiB, N=2097152, batch=256)",
        batch_ram, batch_size, warmup_samples, measure_samples);

    runMixedSizesLatencySuite(batch_size, warmup_samples, measure_samples);
}

BENCHMARK(BM_G1_PingPong_PoolAllocator);
BENCHMARK(BM_G1_PingPong_ObjectPool);
BENCHMARK(BM_G1_PingPong_Arena);
BENCHMARK(BM_G1_PingPong_MultiPool);
BENCHMARK(BM_G1_PingPong_Malloc);
BENCHMARK(BM_G1_PingPong_NewDelete);

BENCHMARK(BM_G2_Batch_PoolAllocator)->Arg(batch_l1)->Arg(batch_l2)->Arg(batch_l3)->Arg(batch_ram);
BENCHMARK(BM_G2_Batch_ObjectPool)->Arg(batch_l1)->Arg(batch_l2)->Arg(batch_l3)->Arg(batch_ram);
BENCHMARK(BM_G2_Batch_Arena)->Arg(batch_l1)->Arg(batch_l2)->Arg(batch_l3)->Arg(batch_ram);
BENCHMARK(BM_G2_Batch_MultiPool)->Arg(batch_l1)->Arg(batch_l2)->Arg(batch_l3)->Arg(batch_ram);
BENCHMARK(BM_G2_Batch_Malloc)->Arg(batch_l1)->Arg(batch_l2)->Arg(batch_l3)->Arg(batch_ram);
BENCHMARK(BM_G2_Batch_NewDelete)->Arg(batch_l1)->Arg(batch_l2)->Arg(batch_l3)->Arg(batch_ram);

BENCHMARK(BM_G2_RAM_RandomFree_PoolAllocator);
BENCHMARK(BM_G2_RAM_RandomFree_Malloc);

BENCHMARK(BM_G3_MixedSizes_MultiPool);
BENCHMARK(BM_G3_MixedSizes_Malloc);
BENCHMARK(BM_G3_MixedSizes_RandomFree_MultiPool);
BENCHMARK(BM_G3_MixedSizes_RandomFree_Malloc);

BENCHMARK(BM_G4_ColdStart_PoolAllocator)->Arg(cold_blocks_64m)->Arg(cold_blocks_128m)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_G4_ColdStart_Arena)->Arg(cold_blocks_64m)->Arg(cold_blocks_128m)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_G4_ColdStart_Malloc)->Arg(cold_blocks_64m)->Arg(cold_blocks_128m)->Unit(benchmark::kMillisecond);
BENCHMARK(BM_G4_ColdStart_NewDelete)->Arg(cold_blocks_64m)->Arg(cold_blocks_128m)->Unit(benchmark::kMillisecond);

int main(int argc, char** argv) {
    bool run_gbench = true;
    bool run_latency = true;

    std::vector<char*> gbench_argv;
    gbench_argv.reserve(static_cast<size_t>(argc));
    gbench_argv.push_back(argv[0]);

    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--only-latency") == 0) {
            run_gbench = false;
            run_latency = true;
        } else if (std::strcmp(argv[i], "--no-latency") == 0) {
            run_latency = false;
        } else {
            gbench_argv.push_back(argv[i]);
        }
    }

    int gbench_argc = static_cast<int>(gbench_argv.size());
    if (run_gbench) {
        benchmark::Initialize(&gbench_argc, gbench_argv.data());
        if (benchmark::ReportUnrecognizedArguments(gbench_argc, gbench_argv.data())) {
            return 1;
        }
        benchmark::RunSpecifiedBenchmarks();
        benchmark::Shutdown();
    }

    if (run_latency) {
        runLatencyBenchmarks();
    }

    return 0;
}