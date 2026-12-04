#pragma once
#include <cassert>

template <typename T>
class DefaultDeleter {
public:
    void operator()(T* ptr) const noexcept {
        delete ptr;
    }
};

template <typename T>
class UniquePtr {
private:
    T* ptr_ = nullptr;
    [[no_unique_address]] DefaultDeleter<T> deleter_;
    friend void swap(UniquePtr& a, UniquePtr& b) noexcept {
        a.swap(b);
    }

public:

    UniquePtr() noexcept = default;

    explicit UniquePtr(T* ptr) noexcept : ptr_(ptr) {}

    UniquePtr(UniquePtr&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }

    UniquePtr& operator=(UniquePtr&& other) noexcept {
        if (this != &other) [[likely]] {
            T* tmpPtr = ptr_;
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
            deleter_(tmpPtr);
        }
        return *this;
    }

    [[nodiscard]] T* get() const noexcept {
        return ptr_;
    }

    [[nodiscard]] T* release() noexcept {
        T* tmpPtr = ptr_;
        ptr_ = nullptr;
        return tmpPtr;
    }

    void reset(T* newPtr = nullptr) noexcept {
        if (ptr_ != newPtr) [[likely]] {
            T* tmpPtr = ptr_;
            ptr_ = newPtr;
            deleter_(tmpPtr);
        }
    }

    void swap(UniquePtr& other) noexcept {
        T* tmpPtr = ptr_;
        ptr_ = other.ptr_;
        other.ptr_ = tmpPtr;
    }

    explicit operator bool() const noexcept {
        return ptr_ != nullptr;
    }

    T& operator*() const noexcept {
        assert(ptr_ != nullptr);
        return *ptr_;
    }

    T* operator->() const noexcept {
        assert(ptr_ != nullptr);
        return ptr_;
    }

    UniquePtr(const UniquePtr& other) = delete;
    UniquePtr& operator=(const UniquePtr& other) = delete;

    ~UniquePtr() {
        deleter_(ptr_);
    }
};