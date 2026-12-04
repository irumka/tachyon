#pragma once
#include <cstddef>
#include <cstdlib>

class MallocBuffer {
private:
    size_t size_ = 0;
    std::byte* ptr_ = nullptr;
public:
    explicit MallocBuffer(size_t size) {
        size_ = size;
        ptr_ = static_cast<std::byte*>(std::malloc(size_));
        if (ptr_ == nullptr) {
            size_ = 0;
            return;
        }
    }

    MallocBuffer(MallocBuffer&& other) noexcept {
        ptr_ = other.ptr_;
        size_ = other.size_;
        other.ptr_ = nullptr;
        other.size_ = 0;
    }

    MallocBuffer& operator=(MallocBuffer&& other) noexcept {
        if (this == &other) {
            return *this;
        }
        std::free(ptr_);
        ptr_ = other.ptr_;
        size_ = other.size_;
        other.ptr_ = nullptr;
        other.size_ = 0;
        return *this;
    }

    ~MallocBuffer() {
        std::free(ptr_);
    }

    [[nodiscard]] std::byte* getPtr() const noexcept {
        return ptr_;
    }

    [[nodiscard]] size_t getSize() const noexcept {
        return size_;
    }

    MallocBuffer(const MallocBuffer&) = delete;
    MallocBuffer& operator=(const MallocBuffer&) = delete;
};
