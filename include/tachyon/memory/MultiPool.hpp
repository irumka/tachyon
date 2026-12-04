#pragma once
#include <vector>
#include <cstddef>
#include <utility>
#include <algorithm>

#include "PoolAllocator.hpp"

class MultiPool {
private:
    std::vector<PoolAllocator> allocators_;
    size_t cap_ = 0;
    size_t allocCount_ = 0;
    size_t maxFrameSize_ = 0;

    size_t BinarySearch(const std::vector<PoolAllocator>& arr, size_t target) const {
        size_t left = 0;
        size_t right = arr.size();

        while (left < right) {
            size_t mid = left + (right - left) / 2;

            if (arr[mid].getFrameSize() < target) {
                left = mid + 1;
            } else {
                right = mid;
            }
        }

        if (left < arr.size()) {
            return left;
        }
        return -1ULL;
    }

public:
    MultiPool(size_t allocCount, size_t cap) : cap_(cap), allocCount_(allocCount) {
        if (cap_ == 0 || allocCount_ == 0) {
            return;
        }
        allocators_.reserve(allocCount_);
        size_t frameSize = 16;
        while (allocators_.size() < allocCount_) {
            allocators_.push_back(PoolAllocator(frameSize, cap_, std::min(frameSize, size_t{64})));
            frameSize *= 2;
        }
        maxFrameSize_ = allocators_.back().getFrameSize();
    }

    [[nodiscard]] void* allocate(size_t size) noexcept {
        if (size == 0 || size > maxFrameSize_) {
            return nullptr;
        }
        size_t index = BinarySearch(allocators_, size);
        if (index == -1ULL) {
            return nullptr;
        }
        return allocators_[index].allocate();
    }

    void deallocate(void* ptr) noexcept {
        if (ptr == nullptr) {
            return;
        }
        for (size_t i = 0; i < allocators_.size(); i++) {
            if (allocators_[i].owns(ptr)) {
                allocators_[i].deallocate(ptr);
                return;
            }
        }
    }

    MultiPool(MultiPool&& other) noexcept {
        cap_ = other.cap_;
        allocCount_ = other.allocCount_;
        maxFrameSize_ = other.maxFrameSize_;
        allocators_ = std::move(other.allocators_);

        other.cap_ = 0;
        other.allocCount_ = 0;
        other.maxFrameSize_ = 0;
        other.allocators_.clear();
    }

    MultiPool& operator=(MultiPool&& other) noexcept {
        if (this != &other) {
            cap_ = other.cap_;
            allocCount_ = other.allocCount_;
            maxFrameSize_ = other.maxFrameSize_;
            allocators_ = std::move(other.allocators_);

            other.cap_ = 0;
            other.allocCount_ = 0;
            other.maxFrameSize_ = 0;
            other.allocators_.clear();
        }
        return *this;
    }

    [[nodiscard]] size_t getCap() const noexcept {
        return cap_;
    }

    [[nodiscard]] size_t getMaxFrameSize() const noexcept {
        return maxFrameSize_;
    }

    [[nodiscard]] size_t getAllocCount() const noexcept {
        return allocCount_;
    }
};