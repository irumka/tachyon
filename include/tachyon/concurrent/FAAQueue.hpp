#pragma once
#include <atomic>
#include <cstdint>
#include <sys/types.h>
#include <array>
#include "EBR.hpp"

template <typename T, size_t N>
class FAAQueue {
    enum class slotState {
        EMPTY,
        BROKEN,
        READY
    };
    struct Slot {
        T data;
        std::atomic<slotState> state = slotState::EMPTY;
    };
    EBR ebr_;
    struct Segment {
        std::atomic<Segment*> segmentPtr_ = nullptr;
        std::array<Slot, N> arr_;
        alignas(64) std::atomic<uint64_t> enqInd_ = 0;
        alignas(64) std::atomic<uint64_t> deqInd_ = 0;
    };
    alignas(64) std::atomic<Segment*> head_ = nullptr;
    alignas(64) std::atomic<Segment*> tail_ = nullptr;

    bool isEmpty() {
        Segment* h = head_.load(std::memory_order_acquire);
        return (h->deqInd_.load(std::memory_order_acquire) >= h->enqInd_.load(std::memory_order_acquire)) && (h->segmentPtr_.load(std::memory_order_acquire) == nullptr);
    }

    public:
    FAAQueue() {
        Segment* seg = new Segment();
        head_.store(seg, std::memory_order_release);
        tail_.store(seg, std::memory_order_release);
    }

    bool enqueue(T x) {
        EpochGuard guard = ebr_.makeGuard();
        while (true) {
            Segment* t = tail_.load(std::memory_order_acquire);
            uint64_t i = t->enqInd_.fetch_add(1, std::memory_order_relaxed);
            if (i >= N) {
                if (!makeSegment(t)) {
                    return false;
                }
                continue;
            }
            t->arr_[i].data = x;
            slotState curState = slotState::EMPTY;
            if (t->arr_[i].state.compare_exchange_strong(curState, slotState::READY, std::memory_order_release)) {
                return true;
            }
        }
    }

    bool dequeue(T& out) {
        EpochGuard guard = ebr_.makeGuard();
        while (true) {
            if (isEmpty()) {
                return false;
            }
            Segment* h = head_.load(std::memory_order_acquire);
            uint64_t i = h->deqInd_.fetch_add(1, std::memory_order_relaxed);
            if (i >= N) {
                if (!retireSegment(h)) {
                    return false;
                }
                continue;
            }
            slotState v = h->arr_[i].state.exchange(slotState::BROKEN, std::memory_order_acq_rel);
            if (v == slotState::READY) {
                out = h->arr_[i].data;
                return true;
            }
        }
    }
    bool makeSegment(Segment* tail) {
        EpochGuard guard = ebr_.makeGuard();
        while (true) {
            Segment* t = tail_.load(std::memory_order_acquire);
            if (tail != t) {
                return true;
            }
            Segment* next = t->segmentPtr_.load(std::memory_order_acquire);
            if (t != tail_.load(std::memory_order_acquire)) {
                continue;
            }
            if (next == nullptr) {
                Segment* newSeg = new Segment;
                Segment* expected = nullptr;
                if (t->segmentPtr_.compare_exchange_strong(expected, newSeg, std::memory_order_release)) {
                    tail_.compare_exchange_strong(t, newSeg, std::memory_order_release);
                    return true;
                }
                delete newSeg;
            } else {
                tail_.compare_exchange_strong(t, next, std::memory_order_release);
            }
        }
    }

    bool retireSegment(Segment* head) {
        EpochGuard guard = ebr_.makeGuard();
        while (true) {
            Segment* h = head_.load(std::memory_order_acquire);
            Segment* t = tail_.load(std::memory_order_acquire);
            Segment* next = h->segmentPtr_.load(std::memory_order_acquire);
            if (head != h) {
                return true;
            }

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
            if (head_.compare_exchange_strong(h, next, std::memory_order_release)) {
                ebr_.retire(h);
                return true;
            }
        }
    }

    FAAQueue(const FAAQueue&) = delete;
    FAAQueue& operator=(const FAAQueue&) = delete;

    ~FAAQueue() {
        Segment* cur = head_.load(std::memory_order_acquire);
        while (cur != nullptr) {
            Segment* temp = cur;
            cur = cur->segmentPtr_.load(std::memory_order_acquire);
            delete temp;
        }
    }
};
