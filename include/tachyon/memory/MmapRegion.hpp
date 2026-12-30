#pragma once
#include <cstddef>
#include <sys/mman.h>

class MmapRegion {
private:
    void* mem_ptr_ = nullptr;
    std::size_t size_ = 0;
public:

    MmapRegion() noexcept = default;

    explicit MmapRegion(std::size_t size) noexcept : size_(size)  {
        if (size_ == 0) [[unlikely]] {
            mem_ptr_ = nullptr;
            size_ = 0;
            return;
        }

        mem_ptr_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE | MAP_HUGETLB, -1, 0);

        if (mem_ptr_ == MAP_FAILED) [[unlikely]] {
            mem_ptr_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0);
        }

        if (mem_ptr_ == MAP_FAILED) [[unlikely]] {
            size_ = 0;
            mem_ptr_ = nullptr;
            return;
        }
    }

    [[nodiscard]] void* GetMemory() const noexcept {
        return mem_ptr_;
    }

    MmapRegion(MmapRegion&& other) noexcept : mem_ptr_(other.mem_ptr_), size_(other.size_) {
        other.mem_ptr_ = nullptr;
        other.size_ = 0;
    }

    MmapRegion& operator=(MmapRegion&& other) noexcept {
        if (this != &other) [[likely]] {
            if (mem_ptr_ != nullptr) {
                munmap(mem_ptr_, size_);
            }
            mem_ptr_ = other.mem_ptr_;
            size_ = other.size_;

            other.mem_ptr_ = nullptr;
            other.size_ = 0;
        }
        return *this;
    }

    MmapRegion(const MmapRegion& other) = delete;
    MmapRegion& operator=(const MmapRegion& other) = delete;


    ~MmapRegion() {
        if (mem_ptr_ != nullptr) {
            munmap(mem_ptr_, size_);
        }
    }
};
