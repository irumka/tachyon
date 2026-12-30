#pragma once

#include <atomic>
#include <bit>
#include <deque>
#include <vector>

#include "tachyon/memory/MmapRegion.hpp"
struct Node {
    size_t data;
    Node* next;
};

inline thread_local std::deque<Node*> tls;

class TreiberStackNaive {
    alignas(64) std::atomic<Node*> head_ = nullptr;
public:
    bool push(size_t x) {
        if (!tls.empty()) {
            Node* n = tls.front();
            tls.pop_front();
            n->next = head_.load(std::memory_order_acquire);
            n->data = x;
            while (!head_.compare_exchange_strong(n->next, n)) {

            }
            return true;
        }
        Node* n = new Node{x, nullptr};
        n->next = head_.load(std::memory_order_acquire);
        n->data = x;
        while (!head_.compare_exchange_strong(n->next, n)) {

        }
        return true;
    }

    bool pop(size_t& out) {
        Node* old = head_.load(std::memory_order_acquire);

        while (old != nullptr) {
            Node* next = old->next;
            if (head_.compare_exchange_strong(old, next)) {
                break;
            }
        }
        if (old == nullptr) {
            return false;
        }
        out = old->data;
        tls.push_back(old);
        return true;
    }

    ~TreiberStackNaive() {
        Node* cur = head_.load(std::memory_order_relaxed);
        while (cur != nullptr) {
            Node* tmp = cur;
            cur = cur->next;
            delete tmp;
        }
    }
};