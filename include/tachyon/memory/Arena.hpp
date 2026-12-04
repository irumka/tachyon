#pragma once
#include <algorithm>

#include "MmapRegion.hpp"

class Arena {
private:
    void* mem_start_ = nullptr;
    void* cur_mem_ = nullptr;
    void* mem_end_ = nullptr;
    size_t cap_ = 0;
    size_t size_ = 0;
    MmapRegion region_;

    [[nodiscard]] static size_t alignUp(size_t value, size_t align) noexcept {
        if (value > std::numeric_limits<size_t>::max() - (align - 1)) {
            return 0;
        }
        return (value + align - 1) & ~(align - 1);
    }

public:
    explicit Arena(size_t cap) : cap_(cap) {
        if (cap_ == 0) {
            return;
        }
        MmapRegion tmp(cap_);
        if (tmp.GetMemory() == nullptr) {
            cap_ = 0;
            mem_start_ = nullptr;
            cur_mem_ = nullptr;
            mem_end_ = nullptr;
            return;
        }
        region_ = std::move(tmp);
        mem_start_ = region_.GetMemory();
        cur_mem_ = mem_start_;
        mem_end_ = static_cast<std::byte*>(mem_start_) + cap_;
    }

    [[nodiscard]] void* Allocate(size_t size) {
        if (size == 0) {
            return nullptr;
        }

        auto* cur =  static_cast<std::byte*>(cur_mem_);
        auto* end =  static_cast<std::byte*>(mem_end_);
        size_t aligned = alignUp(size, 16);

        if (aligned == 0 || cur > end || aligned > static_cast<size_t>(end - cur)) {
            return nullptr;
        }
        void* ptr = cur_mem_;
        cur_mem_ = cur + aligned;
        size_ += aligned;
        return ptr;
    }

    void Reset() {
        cur_mem_ = mem_start_;
        size_ = 0;
    }

    [[nodiscard]] size_t getSize() const noexcept {
        return size_;
    }

    [[nodiscard]] size_t getCap() const noexcept {
        return cap_;
    }

    Arena(Arena&& other) noexcept {
        cap_ = other.cap_;
        size_ = other.size_;
        mem_start_ = other.mem_start_;
        cur_mem_ = other.cur_mem_;
        mem_end_ = other.mem_end_;
        region_ = std::move(other.region_);

        other.cap_ = 0;
        other.size_ = 0;
        other.mem_start_ = nullptr;
        other.cur_mem_ = nullptr;
        other.mem_end_ = nullptr;
    }
    Arena& operator=(Arena&& other) noexcept {
        if (this != &other) [[likely]] {
            cap_ = other.cap_;
            size_ = other.size_;
            mem_start_ = other.mem_start_;
            cur_mem_ = other.cur_mem_;
            mem_end_ = other.mem_end_;
            region_ = std::move(other.region_);

            other.cap_ = 0;
            other.size_ = 0;
            other.mem_start_ = nullptr;
            other.cur_mem_ = nullptr;
            other.mem_end_ = nullptr;
        }
        return *this;
    }
};
