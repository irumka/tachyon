#pragma once
#include <atomic>
#include <utility>
#include <bit>
#include <cassert>
#include <xmmintrin.h>
#include <immintrin.h>
#include <sched.h>

#include "tachyon/core/Constants.hpp"
#include "tachyon/core/Result.hpp"

template<typename T, std::size_t Align = CACHE_LINE_SIZE>
struct alignas(Align) CacheAligned {
    static_assert(Align >= CACHE_LINE_SIZE, "Alignment must be at least CACHE_LINE_SIZE");
    static_assert(std::has_single_bit(Align), "Alignment must be a power of two");
    T value;

    CacheAligned() = default;
    template <typename... Args>
    CacheAligned(std::in_place_t, Args &&... args) : value(std::forward<Args>(args)...) {
    }

    CacheAligned(const CacheAligned &) = delete;

    CacheAligned &operator=(const CacheAligned &) = delete;

    CacheAligned(CacheAligned &&) = default;

    CacheAligned &operator=(CacheAligned &&) = default;

    [[nodiscard]] T& getValue() noexcept {
        return value;
    }

    [[nodiscard]] const T& getValue() const noexcept {
        return value;
    }

    T &operator*() {
        return value;
    }

    T *operator->() {
        return &value;
    }

    const T &operator*() const {
        return value;
    }

    const T *operator->() const {
        return &value;
    }
};

__attribute__((always_inline)) inline void cpuPause() noexcept {
    _mm_pause();
}

uint64_t availableCores();

int currentCore();

bool pinThreadToCore(int core_id);

class SmartBarrier {
private:
    const int threads_counter_ = 0;

    alignas(CACHE_LINE_SIZE)
    std::atomic<int> arrivedCount_{0};

    alignas(CACHE_LINE_SIZE)
    std::atomic<int> generation_{0};
public:
    SmartBarrier(int threads_counter) noexcept : threads_counter_(threads_counter), arrivedCount_(threads_counter) {
        assert(threads_counter > 0);
    }

    void arriveAndWait() noexcept {
        int curGeneration = generation_.load(std::memory_order_acquire);
        int cur = arrivedCount_.fetch_sub(1, std::memory_order_acq_rel);

        if (cur == 1) {
            arrivedCount_.store(threads_counter_, std::memory_order_relaxed);
            generation_.fetch_add(1, std::memory_order_release);
        }

        while (curGeneration == generation_.load(std::memory_order_acquire)) {
            cpuPause();
        }
    }
};