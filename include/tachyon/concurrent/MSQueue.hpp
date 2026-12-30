#pragma once
#include <atomic>
#include "EBR.hpp"

template <typename  T>
class MSQueue {
    struct Node {
        T data;
        std::atomic<Node*> next;
    };
    alignas(64) std::atomic<Node*> head_;
    alignas(64) std::atomic<Node*> tail_;
    EBR ebr_;
public:
    MSQueue() {
        Node* dummy = new Node();
        head_.store(dummy, std::memory_order_relaxed);
        tail_.store(dummy, std::memory_order_relaxed);
    }

    bool push(T x) noexcept {
        EpochGuard guard = ebr_.makeGuard();
        Node* n = new Node{x, nullptr};
        while (true) {
            Node* t = tail_.load(std::memory_order_acquire);
            Node* next = t->next.load(std::memory_order_acquire);
            if (t != tail_.load(std::memory_order_acquire)) {
                continue;
            }
            if (next == nullptr) {
                Node* expected = nullptr;
                if (t->next.compare_exchange_strong(expected, n, std::memory_order_release)) {
                    tail_.compare_exchange_strong(t, n, std::memory_order_release);
                    return true;
                }
            } else {
                tail_.compare_exchange_strong(t, next, std::memory_order_release);
            }
        }
    }

    bool pop(T& out) noexcept {
        EpochGuard guard = ebr_.makeGuard();
        while (true) {
            Node* h = head_.load(std::memory_order_acquire);
            Node* t = tail_.load(std::memory_order_acquire);
            Node* next = h->next.load(std::memory_order_acquire);

            if (h != head_.load(std::memory_order_acquire)) {
                continue;
            }

            if (next == nullptr) [[unlikely]] {
                return false;
            }

            if (h == t) {
                tail_.compare_exchange_strong(t, next, std::memory_order_release);
                continue;
            }
            T value = next->data;
            if (head_.compare_exchange_strong(h, next, std::memory_order_release)) {
                ebr_.retire(h);
                out = value;
                return true;
            }
        }
    }
    MSQueue(const MSQueue&) = delete;
    MSQueue& operator=(const MSQueue&) = delete;


    ~MSQueue() noexcept {
        Node* cur = head_.load(std::memory_order_acquire);
        while (cur != nullptr) {
            Node* temp = cur;
            cur = cur->next.load(std::memory_order_acquire);
            delete temp;
        }
    }
};