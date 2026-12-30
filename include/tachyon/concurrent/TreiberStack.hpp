#pragma once

#include <atomic>

#include "EBR.hpp"
template <typename T>
class TreiberStack {
    struct Node {
        T data;
        Node* next;
    };
    struct TaggedPtr {
        uint64_t packed = 0;
        TaggedPtr() = default;
        TaggedPtr(size_t version, Node* next) {
            packed = static_cast<uint64_t>(version) << 48 | (reinterpret_cast<uint64_t>(next) & 0x0000FFFFFFFFFFFF);
        }

        size_t getVersion() const noexcept {
            return static_cast<size_t>(packed >> 48);
        }

        Node* getNext() const noexcept {
            return reinterpret_cast<Node*>(packed & 0x0000FFFFFFFFFFFF);
        }

        void setValue(size_t version, Node* next) {
            packed = static_cast<uint64_t>(version) << 48 | (reinterpret_cast<uint64_t>(next) & 0x0000FFFFFFFFFFFF);
        }
    };
    alignas(64) std::atomic<TaggedPtr> head_{};
    EBR ebr_;
    static_assert(sizeof(TaggedPtr) == 8);
    static_assert(std::atomic<TaggedPtr>::is_always_lock_free);
public:
    TreiberStack() = default;
    bool push(T x) {
        EpochGuard guard = ebr_.makeGuard();
        Node* n = new Node{x, nullptr};
        TaggedPtr tmpHead = head_.load(std::memory_order_acquire);
        n->next = tmpHead.getNext();
        n->data = x;
        TaggedPtr expected(tmpHead.getVersion(), n->next);
        TaggedPtr desired(tmpHead.getVersion() + 1, n);
        while (!head_.compare_exchange_strong(expected, desired, std::memory_order_release)) {
            desired.setValue(expected.getVersion() + 1, n);
            n->next = expected.getNext();
        }
        return true;
    }

    bool pop(T& out) {
        EpochGuard guard = ebr_.makeGuard();
        TaggedPtr tmpHead = head_.load(std::memory_order_acquire);
        TaggedPtr expected(tmpHead.getVersion(), tmpHead.getNext());
        while (expected.getNext() != nullptr) {
            Node* next = expected.getNext()->next;
            TaggedPtr desired {expected.getVersion() + 1, next};
            if (head_.compare_exchange_strong(expected, desired, std::memory_order_acq_rel)) {
                break;
            }
        }
        if (expected.getNext() == nullptr) {
            return false;
        }
        out = expected.getNext()->data;
        ebr_.retire(expected.getNext());
        return true;
    }
    TreiberStack(TreiberStack&) = delete;
    TreiberStack& operator=(TreiberStack&) = delete;

    ~TreiberStack() {
        TaggedPtr tmpHead = head_.load(std::memory_order_acquire);
        Node* cur = tmpHead.getNext();
        while (cur != nullptr) {
            Node* tmp = cur;
            cur = cur->next;
            delete tmp;
        }
    }
};