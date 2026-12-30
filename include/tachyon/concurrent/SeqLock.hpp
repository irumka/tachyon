#pragma once
#include <atomic>
#include <cstdint>
#include <cstring>
#include <array>
#include <bit>

#include "tachyon/concurrent/AtomicUtils.hpp"

template <typename T>
class alignas(64) SeqLock {
    static constexpr size_t cap_ = std::bit_ceil((sizeof(T) + 7) / 8);
    std::array<std::atomic<uint64_t>, cap_> data_{};
    alignas(64) std::atomic<uint64_t> seq_ = 0;
    static_assert(std::is_trivially_copyable_v<T>);
    static_assert(sizeof(T) > 0);
    static_assert(std::atomic<uint64_t>::is_always_lock_free);

    public:
    SeqLock() = default;
    SeqLock(const T& in) {
        std::array<uint64_t, cap_> data;
        data.fill(0);
        std::memcpy(data.data(), &in, sizeof(T));
        for (size_t i = 0; i < cap_; ++i) {
            data_[i].store(data[i], std::memory_order_relaxed);
        }
    }

    [[nodiscard]] uint64_t getSeq() const noexcept {
        return seq_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool isWriting() const noexcept {
        if ((getSeq() & 1) == 0) {
            return false;
        }
        return true;
    }

    void write(const T& in) noexcept {
        std::array<uint64_t, cap_> data;
        data.fill(0);
        std::memcpy(data.data(), &in, sizeof(T));
        size_t s = seq_.load(std::memory_order_relaxed);
        seq_.store(s + 1, std::memory_order_release);
        std::atomic_thread_fence(std::memory_order_release);
        for (size_t i = 0; i < cap_; ++i) {
            data_[i].store(data[i], std::memory_order_relaxed);
        }
        seq_.store(s + 2, std::memory_order_release);
    }
    [[nodiscard]] T read() const noexcept {
        std::array<uint64_t, cap_> data;
        T ans;
        while (true) {
            uint64_t seq0 = seq_.load(std::memory_order_acquire);
            if ((seq0 & 1) == 0) {
                for (size_t i = 0; i < cap_; ++i) {
                    data[i] = data_[i].load(std::memory_order_relaxed);
                }
                std::atomic_thread_fence(std::memory_order_acquire);
                uint64_t seq1 = seq_.load(std::memory_order_acquire);
                if (seq0 == seq1) {
                    std::memcpy(&ans, data.data(), sizeof(T));
                    return ans;
                }
            } else {
                cpuPause();
            }
        }
    }

    void read(T& out) const noexcept {
        std::array<uint64_t, cap_> data;
        while (true) {
            uint64_t seq0 = seq_.load(std::memory_order_acquire);
            if ((seq0 & 1) == 0) {
                for (size_t i = 0; i < cap_; ++i) {
                    data[i] = data_[i].load(std::memory_order_relaxed);
                }
                std::atomic_thread_fence(std::memory_order_acquire);
                uint64_t seq1 = seq_.load(std::memory_order_acquire);
                if (seq0 == seq1) {
                    std::memcpy(&out, data.data(), sizeof(T));
                    return;
                }
            } else {
                cpuPause();
            }
        }
    }

    [[nodiscard]] bool tryRead(T& out) const noexcept {
        std::array<uint64_t, cap_> data;
        uint64_t seq0 = seq_.load(std::memory_order_acquire);
        if ((seq0 & 1) == 0) {
            for (size_t i = 0; i < cap_; ++i) {
                data[i] = data_[i].load(std::memory_order_relaxed);
            }
            std::atomic_thread_fence(std::memory_order_acquire);
            uint64_t seq1 = seq_.load(std::memory_order_acquire);
            if (seq0 == seq1) {
                std::memcpy(&out, data.data(), sizeof(T));
                return true;
            }
            return false;
        }
        return false;

    }

    SeqLock(const SeqLock&) = delete;
    SeqLock& operator=(const SeqLock&) = delete;
};
