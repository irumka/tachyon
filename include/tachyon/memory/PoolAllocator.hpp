#pragma once

#include <cstddef>
#include <bit>
#include <limits>
#include <new>
#include <utility>
#include <cstdint>

#include "MmapRegion.hpp"


class PoolAllocator {
    struct Node {
        Node* prev = nullptr;
    };
    class FreeList {
        Node* top_ = nullptr;
        size_t counter_ = 0;
    public:
        FreeList() = default;

        void push(void* ptr) noexcept {
            if (ptr == nullptr) {
                return;
            }
            top_ = new (ptr) Node{top_};
            counter_++;
        }

        [[nodiscard]] void* pop() noexcept {
            if (top_ == nullptr) {
                return nullptr;
            }
            Node* temp = top_;
            top_ = temp->prev;
            counter_--;
            return temp;
        }

        [[nodiscard]] size_t getCounter() const noexcept {
            return counter_;
        }

        void clear() noexcept {
            top_ = nullptr;
            counter_ = 0;
        }

        FreeList(FreeList&& other) noexcept {
            top_ = other.top_;
            counter_ = other.counter_;
            other.top_ = nullptr;
            other.counter_ = 0;
        }

        FreeList& operator=(FreeList&& other) noexcept {
            if (this != &other) [[likely]] {
                top_ = other.top_;
                counter_ = other.counter_;
                other.top_ = nullptr;
                other.counter_ = 0;
            }
            return *this;
        }
    };

    FreeList freelist_;
    void* mem_start_ = nullptr;
    void* mem_end_ = nullptr;
    size_t page_size_ = 0;
    size_t frame_size_ = 64;
    size_t align_ = 64;
    size_t cap_;
    MmapRegion mmap_region_;

    [[nodiscard]] static size_t alignUp(size_t value, size_t align) noexcept {
        if (value > std::numeric_limits<size_t>::max() - (align - 1)) {
            return 0;
        }
        return (value + align - 1) & ~(align - 1);
    }

public:
    PoolAllocator(size_t frame_size, size_t cap, size_t alignment = 64) : cap_(cap) {
        if (cap_ == 0 || frame_size == 0) {
            return;
       }

        align_ = std::bit_ceil(alignment);

        if (align_ < sizeof(Node)) {
            align_ = sizeof(Node);
        }

        frame_size_ = alignUp(frame_size, align_);
        if (frame_size_ > std::numeric_limits<size_t>::max() / cap_ || frame_size_ == 0) {
            return;
        }

        page_size_ = frame_size_ * cap_;
        MmapRegion tmp(page_size_);
        if (tmp.GetMemory() == nullptr) {
            page_size_ = 0;
            mem_start_ = nullptr;
            return;
        }

        mmap_region_ = std::move(tmp);
        mem_start_ = mmap_region_.GetMemory();
        mem_end_ = static_cast<std::byte*>(mem_start_) + page_size_;

        std::byte* mem_ptr = static_cast<std::byte*>(mem_start_);
        for (size_t i = 0; i < cap_; i++) {
            freelist_.push(mem_ptr);
            mem_ptr += frame_size_;
        }
    }

    [[nodiscard]] void* allocate() noexcept {
        if (mem_start_ == nullptr) {
            return nullptr;
        }
        void* result = freelist_.pop();
        return result;
    }

    [[nodiscard]] size_t getCap() const noexcept {
        return cap_;
    }

    [[nodiscard]] size_t getFree() const noexcept {
        return freelist_.getCounter();
    }

    [[nodiscard]] size_t getUsed() const noexcept {
        return cap_ - freelist_.getCounter();
    }

    [[nodiscard]] size_t getFrameSize() const noexcept {
        return frame_size_;
    }

    bool isValid() const noexcept {
        return mem_start_ != nullptr;
    }

    bool owns(void* ptr) noexcept {
        return reinterpret_cast<std::uintptr_t>(ptr) >= reinterpret_cast<std::uintptr_t>(mem_start_)
            && reinterpret_cast<std::uintptr_t>(ptr) < reinterpret_cast<std::uintptr_t>(mem_end_);
    }

    void deallocate(void* ptr) noexcept {
        if (reinterpret_cast<std::uintptr_t>(ptr) >= reinterpret_cast<std::uintptr_t>(mem_start_)
            && reinterpret_cast<std::uintptr_t>(ptr) < reinterpret_cast<std::uintptr_t>(mem_end_)) {
            freelist_.push(ptr);
        }
    }

    PoolAllocator(PoolAllocator&& other) noexcept {
        freelist_ = std::move(other.freelist_);
        mem_start_ = other.mem_start_;
        mem_end_ = other.mem_end_;
        page_size_ = other.page_size_;
        frame_size_ = other.frame_size_;
        align_ = other.align_;
        cap_ = other.cap_;
        mmap_region_ = std::move(other.mmap_region_);

        other.freelist_.clear();
        other.mem_start_ = nullptr;
        other.mem_end_ = nullptr;
        other.page_size_ = 0;
        other.frame_size_ = 0;
        other.align_ = 0;
        other.cap_ = 0;
    }

    PoolAllocator& operator=(PoolAllocator&& other) noexcept {
        if (this != &other) [[likely]] {
            freelist_ = std::move(other.freelist_);
            mem_start_ = other.mem_start_;
            mem_end_ = other.mem_end_;
            page_size_ = other.page_size_;
            frame_size_ = other.frame_size_;
            align_ = other.align_;
            cap_ = other.cap_;
            mmap_region_ = std::move(other.mmap_region_);

            other.freelist_.clear();
            other.mem_start_ = nullptr;
            other.mem_end_ = nullptr;
            other.page_size_ = 0;
            other.frame_size_ = 0;
            other.align_ = 0;
            other.cap_ = 0;
        }
        return *this;
    }

    PoolAllocator(const PoolAllocator&) = delete;
    PoolAllocator& operator=(const PoolAllocator&) = delete;

};