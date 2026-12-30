#pragma once
#include <atomic>
#include <bit>
#include <cstddef>
#include <limits>
#include <new>
#include <type_traits>
#include <algorithm>

#include "tachyon/memory/MmapRegion.hpp"

template <typename T>
class MPMCRingBuffer {
    static_assert(std::is_trivially_copyable_v<T>);
    struct Slot {
        std::atomic<uint64_t> seq;
        T data;
    };
    void* mem_ptr_ = nullptr;
    MmapRegion mmap_region_;
    uint64_t cap_ = 0;
    Slot* buffer_ = nullptr;
    static constexpr size_t slotSize_ = sizeof(Slot);
    alignas(64) std::atomic<uint64_t> deqPos = 0;
    alignas(64) std::atomic<uint64_t> enqPos = 0;
    static_assert(std::atomic<uint64_t>::is_always_lock_free);
public:
    explicit MPMCRingBuffer(size_t cap) : cap_(cap) {
        if (cap_ == 0) {
            return;
        }
        size_t max_power = size_t{1} << (std::numeric_limits<size_t>::digits - 1);
        if (cap_ > max_power) {
            cap_ = 0;
            return;
        }
        cap_ = std::bit_ceil(cap_);
        if (cap_ > std::numeric_limits<size_t>::max() / slotSize_) {
            cap_ = 0;
            return;
        }
        MmapRegion tmp(cap_ * slotSize_);
        if (tmp.GetMemory() == nullptr) {
            cap_ = 0;
            return;
        }
        mmap_region_ = std::move(tmp);
        mem_ptr_ = mmap_region_.GetMemory();
        buffer_ = static_cast<Slot*>(mem_ptr_);
        for (size_t i = 0; i < cap_; ++i) {
            new (buffer_ + i) Slot{i, {}};
        }
    }

    [[nodiscard]] bool tryPush(const T& data) noexcept {
        if (cap_ == 0) {
            return false;
        }
        uint64_t enq = enqPos.load(std::memory_order_acquire);
        while (true) {
            int64_t diff = static_cast<int64_t>(buffer_[enq & (cap_ - 1)].seq.load(std::memory_order_acquire) - enq);
            if (diff < 0) {
                return false;
            }
            if (diff == 0) {
                if (enqPos.compare_exchange_strong(enq, enq + 1, std::memory_order_relaxed)) {
                    buffer_[enq & (cap_ - 1)].data = data;
                    buffer_[enq & (cap_ - 1)].seq.store(enq + 1,std::memory_order_release);
                    return true;
                }
            }
            if (diff > 0) {
                enq = enqPos.load(std::memory_order_acquire);
            }
        }
    }


    [[nodiscard]] bool tryPop(T& out) noexcept {
        if (cap_ == 0) {
            return false;
        }
        uint64_t deq = deqPos.load(std::memory_order_acquire);
        while (true) {
            int64_t diff = static_cast<int64_t>(buffer_[deq & (cap_ - 1)].seq.load(std::memory_order_acquire) - (deq + 1));
            if (diff < 0) {
                return false;
            }
            if (diff == 0) {
                if (deqPos.compare_exchange_strong(deq, deq + 1, std::memory_order_relaxed)) {
                    out = buffer_[deq & (cap_ - 1)].data;
                    buffer_[deq & (cap_ - 1)].seq.store(deq + cap_,std::memory_order_release);
                    return true;
                }
            }
            if (diff > 0) {
                deq = deqPos.load(std::memory_order_acquire);
            }
        }
    }

    MPMCRingBuffer (const MPMCRingBuffer&) = delete;
    MPMCRingBuffer& operator=(const MPMCRingBuffer&) = delete;
    ~MPMCRingBuffer() {
        for (uint64_t i = 0; i < cap_; ++i) {
            buffer_[i].~Slot();
        }
    }
};
