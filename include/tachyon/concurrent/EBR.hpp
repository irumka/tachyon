#pragma once
#include <atomic>
#include <format>
#include <memory>
#include <vector>
#include <array>
#include <algorithm>

#include "tachyon/core/Constants.hpp"
struct RetiredNode {
    void* ptr;
    void (*deleter)(void*);
};
struct alignas(64) RetiredBucketCur {
    std::vector<RetiredNode> bucket;
    size_t epoch = 0;
};
struct alignas(64) RetiredBucketPrev {
    std::vector<RetiredNode> bucket;
    size_t epoch = 0;
};
struct alignas(64) RetiredBucketPrevPrev {
    std::vector<RetiredNode> bucket;
    size_t epoch = 0;
};

struct ThreadRecord {
    alignas(64) std::atomic<size_t> localEpoch = 0;
    alignas(64) std::atomic<bool> active = false;
    RetiredBucketCur curBucket;
    RetiredBucketPrev prevBucket;
    RetiredBucketPrevPrev prevPrevBucket;
    size_t guardCounter = 0;
    size_t threadIndex = 0;
    size_t retireCounter = 0;
    alignas(64) std::atomic<bool> isRegistered = false;
};

struct alignas(64) GlobalEpoch {
    std::atomic<size_t> globalEpoch = 0;
};

inline constinit thread_local ThreadRecord* curThreadRecord = nullptr;

struct ThreadRecordCleanup {
    ~ThreadRecordCleanup() noexcept {
        if (curThreadRecord != nullptr) {
            curThreadRecord->active.store(false, std::memory_order_release);
            curThreadRecord->isRegistered.store(false, std::memory_order_release);
            curThreadRecord = nullptr;
        }
    }
};

inline thread_local ThreadRecordCleanup curThreadCleanup;
struct EpochGuard {
    ThreadRecord* threadPtr = nullptr;
    EpochGuard() {
        threadPtr = curThreadRecord;
        if (threadPtr != nullptr) {
            threadPtr->guardCounter++;
        }
    }
public:
    EpochGuard(EpochGuard&& other) {
        threadPtr = other.threadPtr;
        other.threadPtr = nullptr;
    }

    EpochGuard& operator=(EpochGuard&& other) noexcept {
        if (this != &other) [[likely]] {
            if (threadPtr != nullptr) {
                threadPtr->guardCounter--;
                if (threadPtr->guardCounter == 0) {
                    threadPtr->active.store(false, std::memory_order_release);
                }
            }
            threadPtr = other.threadPtr;
            other.threadPtr = nullptr;
        }
        return *this;
    }

    EpochGuard& operator=(const EpochGuard& other) = delete;

    ~EpochGuard() {
        if (threadPtr == nullptr) {
            return;
        }
        threadPtr->guardCounter--;
        if (threadPtr->guardCounter == 0) {
            threadPtr->active.store(false, std::memory_order_release);
        }
    }
    friend class EBR;
};

class EBR {
    GlobalEpoch globalEpoch_;
    std::array<ThreadRecord, MAX_THREADS> threadRecords_;
    public:

    
    bool registerThread() {
        if (curThreadRecord != nullptr && curThreadRecord->isRegistered == true) {
            return false;
        }
        for (size_t i = 0; i < threadRecords_.size(); ++i) {
            if (threadRecords_[i].isRegistered == false) {
                bool expected = false;
                if (threadRecords_[i].isRegistered.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
                    (void)curThreadCleanup;
                    curThreadRecord = &threadRecords_[i];
                    curThreadRecord->threadIndex = i;
                    return true;
                }
            }
        }
        return false;
    }

    EpochGuard makeGuard() {
        if (curThreadRecord == nullptr) {
            registerThread();
        }
        size_t curThread = curThreadRecord->threadIndex;
        if (threadRecords_[curThread].guardCounter == 0) {
            threadRecords_[curThread].active.store(true, std::memory_order_seq_cst);
            threadRecords_[curThread].localEpoch.store(globalEpoch_.globalEpoch.load(std::memory_order_acquire), std::memory_order_release);
        }
        EpochGuard guard;
        return guard;
    }

    bool unregisterThread() {
        if (curThreadRecord == nullptr) {
            return false;
        }
        if (curThreadRecord->isRegistered == false) {
            return false;
        }
        curThreadRecord->isRegistered = false;
        curThreadRecord->active = false;
        curThreadRecord = nullptr;
        return true;
    }

    template <typename T>
    void retire(T* ptr) {
        if (ptr == nullptr || curThreadRecord == nullptr) {
            return;
        }
        retire(static_cast<void*>(ptr), [](void* raw) {
            delete static_cast<T*>(raw);
        });
    }

    void retire(void* ptr, void (*deleter)(void*)) {
        if (ptr == nullptr || curThreadRecord == nullptr) {
            return;
        }
        size_t tmpGlobalEpoch = globalEpoch_.globalEpoch.load(std::memory_order_acquire);
        if (curThreadRecord->curBucket.epoch < tmpGlobalEpoch) {
            tryDelete();
        }
        RetiredNode node{ptr, deleter};
        curThreadRecord->curBucket.bucket.push_back(node);
        curThreadRecord->retireCounter++;
        if (curThreadRecord->retireCounter == 64) {
            curThreadRecord->retireCounter = 0;
            tryAdvanceEpoch();
        }
    }

    bool tryDelete() {
        size_t tmpGlobalEpoch = globalEpoch_.globalEpoch.load(std::memory_order_acquire);
        ThreadRecord* curThread = curThreadRecord;
        bool rotated = false;
        if (!curThread) {
            return false;
        }
        while (curThread->curBucket.epoch + 2 <= tmpGlobalEpoch ||
            curThread->prevBucket.epoch + 2 <= tmpGlobalEpoch ||
            curThread->prevPrevBucket.epoch + 2 <= tmpGlobalEpoch || curThread->curBucket.epoch < tmpGlobalEpoch) {
            if (curThread->curBucket.epoch + 2 <= tmpGlobalEpoch ||
                curThread->prevBucket.epoch + 2 <= tmpGlobalEpoch ||
                curThread->prevPrevBucket.epoch + 2 <= tmpGlobalEpoch || curThread->curBucket.epoch < tmpGlobalEpoch) {
                if (curThread->prevPrevBucket.epoch + 2 <= tmpGlobalEpoch) {
                    for (size_t i = 0; i < curThread->prevPrevBucket.bucket.size(); ++i) {
                        curThread->prevPrevBucket.bucket[i].deleter(curThread->prevPrevBucket.bucket[i].ptr);
                    }
                    curThread->prevPrevBucket.bucket.clear();
                }
                if (!curThread->prevPrevBucket.bucket.empty()) {
                    return false;
                }
                std::swap(curThread->prevPrevBucket.bucket, curThread->prevBucket.bucket);
                std::swap(curThread->prevPrevBucket.epoch, curThread->prevBucket.epoch);

                std::swap(curThread->prevBucket.bucket, curThread->curBucket.bucket);
                std::swap(curThread->prevBucket.epoch, curThread->curBucket.epoch);

                curThread->curBucket.epoch = tmpGlobalEpoch;
                rotated = true;
            }
        }
        return rotated;
    }

    bool tryAdvanceEpoch() {
        size_t currentEpoch = globalEpoch_.globalEpoch.load(std::memory_order_acquire);
        for (size_t i = 0; i < threadRecords_.size(); ++i) {
            if (threadRecords_[i].active == true && threadRecords_[i].localEpoch != currentEpoch) {
                return false;
            }
        }
        if (globalEpoch_.globalEpoch.compare_exchange_strong(currentEpoch, currentEpoch + 1, std::memory_order_release)) {
            tryDelete();
            return true;
        }
        return false;
    }

    ~EBR() {
        globalEpoch_.globalEpoch.store(0, std::memory_order_relaxed);
        for (size_t i = 0; i < threadRecords_.size(); ++i) {
            threadRecords_[i].localEpoch = 0;
            threadRecords_[i].active = false;
            for (size_t j = 0; j < threadRecords_[i].prevPrevBucket.bucket.size(); ++j) {
                threadRecords_[i].prevPrevBucket.bucket[j].deleter(threadRecords_[i].prevPrevBucket.bucket[j].ptr);
            }
            threadRecords_[i].prevPrevBucket.bucket.clear();
            for (size_t j = 0; j < threadRecords_[i].prevBucket.bucket.size(); ++j) {
                threadRecords_[i].prevBucket.bucket[j].deleter(threadRecords_[i].prevBucket.bucket[j].ptr);
            }
            threadRecords_[i].prevBucket.bucket.clear();
            for (size_t j = 0; j < threadRecords_[i].curBucket.bucket.size(); ++j) {
                threadRecords_[i].curBucket.bucket[j].deleter(threadRecords_[i].curBucket.bucket[j].ptr);
            }
            threadRecords_[i].curBucket.bucket.clear();
            threadRecords_[i].guardCounter = 0;
            threadRecords_[i].threadIndex = 0;
            curThreadRecord = nullptr;
        }
    }
};
