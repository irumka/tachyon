#pragma once
#include "MPMCRingBuffer.hpp"
#include "MSQueue.hpp"
#include "EBR.hpp"
#include "../core/Constants.hpp"
#include "TreiberStack.hpp"
#include <sys/mman.h>
#include <bit>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <memory>

class ThreadSavePool;

enum class Kind : uint8_t {
    small,
    medium,
    huge
};

enum class State {
    active,
    full,
    abandoned
};

inline constexpr size_t NUM_SIZE_CLASSES = 42;

inline constexpr std::array<uint32_t, NUM_SIZE_CLASSES> SIZE_CLASSES = {
    16, 32, 48, 64, 80, 96, 112, 128,
    160, 192, 224, 256,
    320, 384, 448, 512,
    640, 768, 896, 1024,
    1280, 1536, 1792, 2048,
    2560, 3072, 3584, 4096,

    6144, 8192,
    12288, 16384,
    24576, 32768,
    49152, 65536,
    98304, 131072,
    196608, 262144,
    393216, 524288
};

inline constexpr std::array<uint32_t, NUM_SIZE_CLASSES> CLASS_CAPASITY = {
    4096, 2048, 1365, 1024, 819, 682, 585, 512,
    409, 341, 292, 256,
    204, 170, 146, 128,
    102, 85, 73, 64,
    51, 42, 36, 32,
    25, 21, 18, 16,

    330, 248,
    165, 124,
    82, 62,
    41, 31,
    20, 15,
    10, 7,
    5, 3
};

uint8_t getIndex(size_t value) {
    if (value <= 16) {
        return 0;
    }
    size_t x = value - 1;
    size_t b = static_cast<size_t>(std::max(std::bit_width(x) - 1, 6));
    size_t m = (b >= 12);
    size_t shift = (b - 2) + m;
    size_t base = (b << (2 - m)) + 26 * m - 24;
    return static_cast<uint8_t>((x >> shift) + base);
}

struct alignas(128) SegmentHeader {
    uint64_t mappedSize;
    SegmentHeader* nextSeg = nullptr;
    SegmentHeader* prevSeg = nullptr;
    uint32_t pagesMap = (1U << 31) - 1;
    uint32_t usedPages = 0;
    Kind kind;
    bool isHugeTLB;
    char padding0[30];

    std::atomic<uint64_t> ownerID{0};
    std::atomic<uint32_t> remotePendingMask{0};
    std::atomic<uint32_t> abandonedPagesCount{0};
    SegmentHeader* nextRetired = nullptr;
    static void reclaim(void* raw) noexcept;
    char padding1[40];
};
static_assert(sizeof(SegmentHeader) == 128);

struct Node {
    Node* prev = nullptr;
};

class FreeList {
    Node* top_ = nullptr;
    size_t counter_ = 0;
    friend ThreadSavePool;
public:
    FreeList() = default;

    void push(void* ptr) noexcept {
        if (ptr == nullptr) {
            return;
        }
        top_ = new (ptr) Node{top_};
        counter_++;
    }

    [[nodiscard]] void* pop() noexcept {
        if (top_ == nullptr) {
            return nullptr;
        }
        Node* temp = top_;
        top_ = temp->prev;
        counter_--;
        return temp;
    }

    [[nodiscard]] size_t getCounter() const noexcept {
        return counter_;
    }

    void clear() noexcept {
        top_ = nullptr;
        counter_ = 0;
    }

    FreeList(FreeList&& other) noexcept {
        top_ = other.top_;
        counter_ = other.counter_;
        other.top_ = nullptr;
        other.counter_ = 0;
    }

    FreeList& operator=(FreeList&& other) noexcept {
        if (this != &other) [[likely]] {
            top_ = other.top_;
            counter_ = other.counter_;
            other.top_ = nullptr;
            other.counter_ = 0;
        }
        return *this;
    }
};

class RemoteFreeList {
    std::atomic<Node*> top_{nullptr};
    friend ThreadSavePool;
public:
    RemoteFreeList() = default;

     bool push(void* ptr) noexcept {
        if (ptr == nullptr) {
            return false;
        }
        Node* n = new (ptr) Node{nullptr};
        n->prev = top_.load(std::memory_order_relaxed);
        while (!top_.compare_exchange_strong(n->prev, n, std::memory_order_release, std::memory_order_relaxed)) {
        }
         return n->prev == nullptr;
    }

    void clear() noexcept {
        top_.store(nullptr, std::memory_order_release);
    }
};

struct alignas(128) PageHeader {
    SegmentHeader* seg = nullptr;
    std::atomic<uint64_t> ownerID;
    uint32_t blockSize = 0;
    uint32_t cap;
    uint8_t classIndex;
    uint8_t pageIndex;
    char padding0[102];

    FreeList freeMem;
    FreeList localFreeMem;
    Node* remoteCache = nullptr;
    std::byte* bumpCursor = nullptr;
    std::byte* bumpEnd = nullptr;
    PageHeader* nextPage = nullptr;
    PageHeader* prevPage = nullptr;
    uint32_t usedCount = 0;
    bool inActiveList = false;
    char padding1[51];

    RemoteFreeList remoteFree;
    std::atomic<PageHeader*> nextAbandoned;
    char padding2[112];
};
static_assert(sizeof(PageHeader) == 384);

constexpr size_t SMALL_PAGE_SIZE = 65536;
constexpr size_t MEDIUM_PAGE_SIZE = 2031616;
constexpr size_t PAGE_META_SIZE = sizeof(PageHeader);
constexpr size_t SEGMENT_META_SIZE = sizeof(SegmentHeader);

class PageHeaderList {
    PageHeader* head_ = nullptr;
    PageHeader* tail_ = nullptr;
public:
    void pushBack(PageHeader* ptr) {
        ptr->prevPage = tail_;
        ptr->nextPage = nullptr;
        if (tail_) {
            tail_->nextPage = ptr;
        } else {
            head_ = ptr;
        }

        tail_ = ptr;
    }

    bool remove(PageHeader* ptr) {
        if (ptr == nullptr) {
            return false;
        }
        PageHeader* left = ptr->prevPage;
        PageHeader* right = ptr->nextPage;
        if (left == nullptr && right == nullptr) {
            if (head_ != ptr) {
                ptr->prevPage = nullptr;
                ptr->nextPage = nullptr;
                return false;
            }
            head_ = nullptr;
            tail_ = nullptr;
            ptr->prevPage = nullptr;
            ptr->nextPage = nullptr;
            return true;
        }
        if (left != nullptr && right == nullptr) {
            tail_ = left;
            left->nextPage = nullptr;
            ptr->prevPage = nullptr;
            ptr->nextPage = nullptr;
            return true;
        }
        if (left == nullptr && right != nullptr) {
            head_ = right;
            right->prevPage = nullptr;
            ptr->prevPage = nullptr;
            ptr->nextPage = nullptr;
            return true;
        }
        left->nextPage = right;
        right->prevPage = left;
        ptr->nextPage = nullptr;
        ptr->prevPage = nullptr;
        return true;
    }

    PageHeader* getHead() noexcept {
        return head_;
    }
};

class ThreadSavePool {
    friend struct SegmentHeader;
    static inline MPMCRingBuffer<SegmentHeader*> segmentCache_{8};
    static inline EBR ebr_;
    static inline std::array<TreiberStack<PageHeader*>, 42> abandonedQueue_;
    std::atomic<size_t> nextOwnerID = 1;

    void registerThread() {
        curThreadHeap = std::make_unique<ThreadHeap>(nextOwnerID.fetch_add(1, std::memory_order_relaxed));
    }

    static void* getMemory(size_t cap) noexcept {
        void* ptr = mmap(nullptr, cap, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE | MAP_HUGETLB, -1, 0);
        if (ptr != MAP_FAILED) {
            return ptr;
        }
        size_t allocSize = cap + HUGE_PAGE_SIZE;
        void* raw = mmap(nullptr, allocSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0);
        if (raw == MAP_FAILED) {
            return MAP_FAILED;
        }
        uintptr_t rawAddr = reinterpret_cast<uintptr_t>(raw);
        uintptr_t alignedAddr = (rawAddr + HUGE_PAGE_SIZE - 1) & ~(static_cast<uintptr_t>(HUGE_PAGE_SIZE) - 1);
        size_t prefix = alignedAddr - rawAddr;
        size_t suffix = (rawAddr + allocSize) - (alignedAddr + cap);
        if (prefix > 0) {
            munmap(raw, prefix);
        }
        if (suffix > 0) {
            munmap(reinterpret_cast<void*>(alignedAddr + cap), suffix);
        }
        return reinterpret_cast<void*>(alignedAddr);
    }

    class ThreadHeap {
        friend ThreadSavePool;
        uint64_t ownerID_;
        SegmentHeader* header_ = nullptr;
        std::array<PageHeaderList, NUM_SIZE_CLASSES> activePages_;
        std::array<PageHeaderList, NUM_SIZE_CLASSES> fullpages_;
        static inline thread_local bool tlsHeapDestroyed = false;

        void collectPage(PageHeader* page) {
            if (page->remoteCache != nullptr) {
                Node* cacheTail = page->remoteCache;
                uint32_t cacheCount = 1;
                while (cacheTail->prev != nullptr) {
                    cacheTail = cacheTail->prev;
                    cacheCount++;
                }
                page->usedCount -= cacheCount;
                cacheTail->prev = page->freeMem.top_;
                page->freeMem.top_ = page->remoteCache;
                page->freeMem.counter_ += static_cast<size_t>(cacheCount);
                page->remoteCache = nullptr;
            }
            Node* remoteHead = page->remoteFree.top_.exchange(nullptr, std::memory_order_acquire);
            if (remoteHead != nullptr) {
                Node* remoteTail = remoteHead;
                uint32_t remoteCount = 1;
                while (remoteTail->prev != nullptr) {
                    remoteTail = remoteTail->prev;
                    remoteCount++;
                }
                page->usedCount -= remoteCount;
                remoteTail->prev = page->freeMem.top_;
                page->freeMem.top_ = remoteHead;
                page->freeMem.counter_ += static_cast<size_t>(remoteCount);
            }
            if (page->localFreeMem.top_ != nullptr) {
                if (page->freeMem.top_ == nullptr) {
                    page->freeMem = std::move(page->localFreeMem);
                } else {
                    Node* temp = page->localFreeMem.top_;
                    while (temp->prev != nullptr) {
                        temp = temp->prev;
                    }
                    temp->prev = page->freeMem.top_;
                    page->freeMem.top_ = page->localFreeMem.top_;
                    page->freeMem.counter_ += page->localFreeMem.counter_;
                    page->localFreeMem.clear();
                }
            }
        }

        PageHeader* openPage(SegmentHeader* seg, uint8_t classIndex, uint8_t pageIndex) noexcept {
            PageHeader* page = reinterpret_cast<PageHeader*>(reinterpret_cast<std::byte*>(seg) + SEGMENT_META_SIZE + (pageIndex * PAGE_META_SIZE));
            page->classIndex = classIndex;
            page->bumpCursor = reinterpret_cast<std::byte*>(seg) + SMALL_PAGE_SIZE * (pageIndex + 1);
            page->cap = CLASS_CAPASITY[classIndex];
            if (classIndex < 28) {
                page->seg->pagesMap &= ~(1U << pageIndex);
            } else {
                page->seg->pagesMap = 0;
            }
            page->freeMem.clear();
            page->localFreeMem.clear();
            page->remoteCache = nullptr;
            page->inActiveList = true;
            page->usedCount = 0;
            page->seg->usedPages++;
            page->blockSize = SIZE_CLASSES[classIndex];
            page->bumpEnd = page->bumpCursor + static_cast<size_t>(page->cap) * page->blockSize;
            activePages_[classIndex].pushBack(page);
            return page;
        }

        SegmentHeader* initSegment(void* ptr, uint8_t classInd) noexcept {
            SegmentHeader* result = new (ptr) SegmentHeader();
            result->isHugeTLB = true;
            result->ownerID.store(ownerID_, std::memory_order_relaxed);
            uint8_t frameCounter = 0;
            if (classInd < 28) {
                result->kind = Kind::small;
                frameCounter = 31;
            } else {
                result->kind = Kind::medium;
                result->pagesMap = 0;
                frameCounter = 1;
            }
            result->mappedSize = HUGE_PAGE_SIZE;
            std::byte* cursor = static_cast<std::byte*>(ptr) + sizeof(SegmentHeader);
            PageHeader* tmpPage = new (cursor) PageHeader();
            tmpPage->ownerID.store(ownerID_, std::memory_order_relaxed);
            tmpPage->pageIndex = 0;
            tmpPage->seg = result;
            cursor += sizeof(PageHeader);
            for (uint8_t i = 1; i < frameCounter; i++) {
                tmpPage = new (cursor) PageHeader();
                tmpPage->ownerID.store(ownerID_, std::memory_order_relaxed);
                tmpPage->pageIndex = i;
                tmpPage->seg = result;
                cursor += sizeof(PageHeader);
            }
            return result;
        }

        SegmentHeader* pushSegment(void* ptr, uint8_t classInd) noexcept {
            if (header_ == nullptr) [[unlikely]] {
                header_ = initSegment(ptr, classInd);
                return header_;
            }
            SegmentHeader* newSegment = initSegment(ptr, classInd);
            header_->prevSeg = newSegment;
            newSegment->nextSeg = header_;
            header_ = newSegment;
            return header_;
        }

    public:
        ThreadHeap(uint64_t ownerID) : ownerID_(ownerID) {

        }

        void* allocate(uint8_t classInd) {
            PageHeader* head = activePages_[classInd].getHead();
            while (head != nullptr) {
                if (head->freeMem.top_ != nullptr) {
                    head->usedCount++;
                    return head->freeMem.pop();
                }

                if (head->remoteCache != nullptr) {
                    Node* n = head->remoteCache;
                    head->remoteCache = n->prev;
                    return n;
                }

                if (head->localFreeMem.top_ != nullptr) {
                    head->freeMem = std::move(head->localFreeMem);
                    head->usedCount++;
                    return head->freeMem.pop();
                }

                if (head->bumpCursor + head->blockSize <= head->bumpEnd) {
                    void* bump = head->bumpCursor;
                    head->bumpCursor += head->blockSize;
                    head->usedCount++;
                    return bump;
                }

                Node* remoteHead = head->remoteFree.top_.exchange(nullptr, std::memory_order_acquire);
                if (remoteHead != nullptr) {
                    head->remoteCache = remoteHead->prev;
                    return remoteHead;
                }
                PageHeader* next = head->nextPage;
                activePages_[classInd].remove(head);
                head->inActiveList = false;
                head = next;
            }

            SegmentHeader* tmp = header_;

            while (tmp != nullptr) {
                if (tmp->remotePendingMask.load(std::memory_order_relaxed) != 0) {
                    uint32_t mask = tmp->remotePendingMask.exchange(0U, std::memory_order_acquire);
                    PageHeader* found = nullptr;
                    while (mask != 0U) {
                        uint8_t pageIndex = static_cast<uint8_t>(std::countr_zero(mask));
                        mask &= (mask - 1U);
                        PageHeader* page = reinterpret_cast<PageHeader*>(reinterpret_cast<std::byte*>(tmp) + SEGMENT_META_SIZE + static_cast<size_t>(pageIndex) * PAGE_META_SIZE);
                        if (page->remoteCache == nullptr) {
                            page->remoteCache = page->remoteFree.top_.exchange(nullptr, std::memory_order_acquire);
                        } else {
                            collectPage(page);
                        }
                        bool hasFree = (page->freeMem.top_ != nullptr) || (page->remoteCache != nullptr);
                        if (hasFree && page->inActiveList == false) {
                            activePages_[page->classIndex].pushBack(page);
                            page->inActiveList = true;
                        }
                        if (found == nullptr && page->classIndex == classInd && hasFree) {
                            found = page;
                        }
                    }

                    if (found != nullptr) {
                        if (found->remoteCache != nullptr) {
                            Node* n = found->remoteCache;
                            found->remoteCache = n->prev;
                            return n;
                        }
                        found->usedCount++;
                        return found->freeMem.pop();
                    }
                }
                tmp = tmp->nextSeg;
            }

            PageHeader* full = fullpages_[classInd].getHead();
            while (full != nullptr) {
                PageHeader* nextFull = full->nextPage;
                collectPage(full);
                if (full->freeMem.top_ != nullptr) {
                    fullpages_[classInd].remove(full);
                    activePages_[classInd].pushBack(full);
                    full->inActiveList = true;
                    full->usedCount++;
                    return full->freeMem.pop();
                }
                full = nextFull;
            }

            PageHeader* abandoned = nullptr;
            while (abandonedQueue_[classInd].pop(abandoned)) {
                abandoned->ownerID.store(ownerID_, std::memory_order_release);
                collectPage(abandoned);
                if (abandoned->freeMem.top_ != nullptr) {
                    activePages_[classInd].pushBack(abandoned);
                    abandoned->inActiveList = true;
                    abandoned->usedCount++;
                    return abandoned->freeMem.pop();
                }
                if (abandoned->usedCount == 0) {
                    if (abandoned->seg->abandonedPagesCount.fetch_sub(1U, std::memory_order_acq_rel) == 1U) {
                        ebr_.retire(abandoned->seg, &SegmentHeader::reclaim);
                    }
                    continue;
                }
                fullpages_[classInd].pushBack(abandoned);
                abandoned->inActiveList = false;
            }

            SegmentHeader* cachedSeg = nullptr;
            if (segmentCache_.tryPop(cachedSeg)) {
                SegmentHeader* tmpSeg = pushSegment(cachedSeg, classInd);
                openPage(tmpSeg, classInd, 0);
                head = activePages_[classInd].getHead();
                void* bump = head->bumpCursor;
                head->bumpCursor += head->blockSize;
                head->usedCount++;
                return bump;
            }

            tmp = header_;

            if (classInd < 28) {
                while (tmp != nullptr) {
                    if (tmp->kind == Kind::small && (tmp->pagesMap & 2147483647) != 0) {
                        uint8_t pageIndex = static_cast<uint8_t>(std::countr_zero(tmp->pagesMap));
                        openPage(tmp, classInd, pageIndex);
                        PageHeader* page = activePages_[classInd].getHead();
                        void* bump = page->bumpCursor;
                        page->bumpCursor += page->blockSize;
                        page->usedCount++;
                        return bump;
                    }
                    tmp = tmp->nextSeg;
                }
            }
            void* memptr = getMemory(HUGE_PAGE_SIZE);

            if (memptr != MAP_FAILED) {
                SegmentHeader* tmpSeg = pushSegment(memptr, classInd);
                openPage(tmpSeg, classInd, 0);
                head = activePages_[classInd].getHead();
                void* bump = head->bumpCursor;
                head->bumpCursor += head->blockSize;
                head->usedCount++;
                return bump;
            }
            return nullptr;
        }

        uint64_t getID() const noexcept {
            return ownerID_;
        }

        void deallocate(void* ptr, PageHeader* page, SegmentHeader* seg, uint8_t pageIndex) noexcept {
            page->localFreeMem.push(ptr);
            page->usedCount--;
            if (page->usedCount > 0 && page->inActiveList == true) {
                return;
            }
            if (page->usedCount > 0 && page->inActiveList == false) {
                if (seg->ownerID.load(std::memory_order_relaxed) == 0) {
                    curThreadHeap->fullpages_[page->classIndex].remove(page);
                }
                curThreadHeap->activePages_[page->classIndex].pushBack(page);
                page->inActiveList = true;
                return;
            }
            if (page->usedCount == 0) {
                if (page->prevPage == nullptr && page->nextPage == nullptr) {
                    return;
                }
                curThreadHeap->activePages_[page->classIndex].remove(page);
                page->inActiveList = false;
                if (seg->ownerID.load(std::memory_order_acquire) == 0) {
                    if (seg->abandonedPagesCount.fetch_sub(1U, std::memory_order_acq_rel) == 1U) {
                        ebr_.retire(seg, &SegmentHeader::reclaim);
                    }
                    return;
                }
                if (seg->kind == Kind::small) {
                    page->seg->pagesMap |= (1U << pageIndex);
                }
                seg->usedPages--;
                if (seg->usedPages == 0) {
                    if (seg->prevSeg != nullptr) {
                        seg->prevSeg->nextSeg = seg->nextSeg;
                    } else {
                        header_ = seg->nextSeg;
                    }
                    if (seg->nextSeg != nullptr) {
                        seg->nextSeg->prevSeg = seg->prevSeg;
                    }
                    ebr_.retire(seg, &SegmentHeader::reclaim);
                }
            }
        }

        ~ThreadHeap() {
            for (size_t classInd = 0; classInd < NUM_SIZE_CLASSES; classInd++) {
                PageHeader* page = activePages_[classInd].getHead();
                while (page != nullptr) {
                    PageHeader* nextPage = page->nextPage;
                    activePages_[classInd].remove(page);
                    page->inActiveList = false;
                    if (page->seg->ownerID.load(std::memory_order_acquire) == 0) {
                        collectPage(page);
                        if (page->usedCount == 0 && page->seg->abandonedPagesCount.fetch_sub(1U, std::memory_order_acq_rel) == 1U) {
                            ebr_.retire(page->seg, &SegmentHeader::reclaim);
                        } else if (page->usedCount > 0) {
                            page->ownerID.store(0, std::memory_order_release);
                            static_cast<void>(abandonedQueue_[page->classIndex].push(page));
                        }
                    }
                    page = nextPage;
                }
                page = fullpages_[classInd].getHead();
                while (page != nullptr) {
                    PageHeader* nextPage = page->nextPage;
                    fullpages_[classInd].remove(page);
                    page->inActiveList = false;
                    collectPage(page);
                    if (page->usedCount == 0 && page->seg->abandonedPagesCount.fetch_sub(1U, std::memory_order_acq_rel) == 1U) {
                        ebr_.retire(page->seg);
                    } else if (page->usedCount > 0) {
                        page->ownerID.store(0, std::memory_order_release);
                        static_cast<void>(abandonedQueue_[page->classIndex].push(page));
                    }
                    page = nextPage;
                }
            }

            SegmentHeader* segment = header_;
            header_ = nullptr;
            while (segment != nullptr) {
                SegmentHeader* nextSeg = segment->nextSeg;
                segment->nextSeg = nullptr;
                segment->prevSeg = nullptr;
                segment->remotePendingMask.exchange(0U, std::memory_order_acq_rel);

                uint32_t openMask = 1U;
                if (segment->kind == Kind::small) {
                    openMask = (~segment->pagesMap) & 2'147'483'647U;
                }

                PageHeader* livePages[31];
                uint32_t liveCount = 0;
                while (openMask != 0U) {
                    uint8_t pageIndex = static_cast<uint8_t>(std::countr_zero(openMask));
                    openMask &= (openMask - 1U);
                    PageHeader* page = reinterpret_cast<PageHeader*>(reinterpret_cast<std::byte*>(segment) + SEGMENT_META_SIZE + static_cast<size_t>(pageIndex) * PAGE_META_SIZE);
                    collectPage(page);
                    if (page->usedCount == 0) {
                        if (segment->kind == Kind::small) {
                            segment->pagesMap |= (1U << pageIndex);
                        }
                    } else {
                        page->prevPage = nullptr;
                        page->nextPage = nullptr;
                        page->inActiveList = false;
                        livePages[liveCount++] = page;
                    }
                }

                if (liveCount == 0) {
                    ebr_.retire(segment, &SegmentHeader::reclaim);
                } else {
                    segment->abandonedPagesCount.store(liveCount, std::memory_order_relaxed);
                    segment->ownerID.store(0, std::memory_order_release);
                    for (uint32_t i = 0; i < liveCount; i++) {
                        livePages[i]->ownerID.store(0, std::memory_order_release);
                        static_cast<void>(abandonedQueue_[livePages[i]->classIndex].push(livePages[i]));
                    }
                }
                segment = nextSeg;
            }
        tlsHeapDestroyed = true;
        ebr_.unregisterThread();
        }
    };
    static inline constinit thread_local std::unique_ptr<ThreadHeap> curThreadHeap = nullptr;
public:
    ThreadSavePool() = default;
    [[nodiscard]] void* allocate(size_t cap) noexcept {
        if (cap > 524288) {
            size_t total = (cap + 4096U + static_cast<size_t>(HUGE_PAGE_SIZE) - 1U) & ~(static_cast<size_t>(HUGE_PAGE_SIZE) - 1U);
            void* memptr = getMemory(total);
            if (memptr == MAP_FAILED) {
                return nullptr;
            }
            SegmentHeader* hugeSegment = new (memptr) SegmentHeader();
            hugeSegment->kind = Kind::huge;
            hugeSegment->mappedSize = total;
            return reinterpret_cast<void*>(reinterpret_cast<std::byte*>(hugeSegment) + 4096);
        }

        uint8_t ind = getIndex(cap);

        if (curThreadHeap == nullptr) [[unlikely]] {
            registerThread();
        }


        void* memptr = curThreadHeap->allocate(ind);
        return memptr;
    }

    void deallocate(void* ptr) noexcept {
        if (ptr == nullptr) [[unlikely]] {
            return;
        }
        SegmentHeader* seg = reinterpret_cast<SegmentHeader*>(reinterpret_cast<uintptr_t>(ptr) & ~(static_cast<uintptr_t>(HUGE_PAGE_SIZE) - 1));
        if (seg->kind == Kind::huge) [[unlikely]] {
            EpochGuard guard = ebr_.makeGuard();
            ebr_.retire(seg, &SegmentHeader::reclaim);
            return;
        }

        uint8_t pageIndex = 0U;
        if (seg->kind == Kind::small) [[likely]] {
            uintptr_t offset = reinterpret_cast<uintptr_t>(ptr) & (static_cast<uintptr_t>(HUGE_PAGE_SIZE) - 1);
            pageIndex = static_cast<uint8_t>((offset >> 16) - 1U);
        }

        PageHeader* page = reinterpret_cast<PageHeader*>(reinterpret_cast<std::byte*>(seg) + SEGMENT_META_SIZE + static_cast<size_t>(pageIndex) * PAGE_META_SIZE);
        uint64_t myID = 0;
        if (!ThreadHeap::tlsHeapDestroyed && curThreadHeap != nullptr) [[likely]] {
            myID = curThreadHeap->getID();
        }
        uint64_t pageOwnerID = page->ownerID.load(std::memory_order_relaxed);
        if (myID > 0 && pageOwnerID == myID) [[likely]] {
            curThreadHeap->deallocate(ptr, page, seg, pageIndex);
        } else {
            EpochGuard guard = ebr_.makeGuard();
            if (page->remoteFree.push(ptr)) {
                seg->remotePendingMask.fetch_or(1U << pageIndex, std::memory_order_release);
            }
        }
    }

    ~ThreadSavePool() noexcept {
        for (size_t classInd = 0; classInd < NUM_SIZE_CLASSES; classInd++) {
            PageHeader* page = nullptr;
            while (abandonedQueue_[classInd].pop(page)) {
                if (page->seg->abandonedPagesCount.fetch_sub(1U, std::memory_order_acq_rel) == 1U) {
                    munmap(page->seg, page->seg->mappedSize);
                }
            }
        }
        ebr_.tryAdvanceEpoch();
        ebr_.tryAdvanceEpoch();
        SegmentHeader* seg = nullptr;
        while (segmentCache_.tryPop(seg)) {
            munmap(seg, seg->mappedSize);
        }
    }
};

inline void SegmentHeader::reclaim(void* ptr) noexcept {
    SegmentHeader* seg = static_cast<SegmentHeader*>(ptr);
    if (seg->kind == Kind::huge || !ThreadSavePool::segmentCache_.tryPush(seg)) {
        munmap(seg, seg->mappedSize);
    }
}
