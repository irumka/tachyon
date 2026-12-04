#pragma once
#include "PoolAllocator.hpp"

template <typename T>
class ObjectPool {
private:
    PoolAllocator allocator_;
public:
    explicit ObjectPool(size_t cap) : allocator_(sizeof(T), cap, alignof(T)) {

    }
    [[nodiscard]] T* create(T value) {
        void* ptr = allocator_.allocate();
        if (ptr == nullptr) {
            return nullptr;
        }
        T* typePtr = new (ptr) T{value};
        return typePtr;
    }

    void destroy(T* ptr) noexcept {
        if (ptr == nullptr) {
            return;
        }
        ptr->~T();
        allocator_.deallocate(static_cast<void*>(ptr));
    }
};