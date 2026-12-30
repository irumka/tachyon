#pragma once
#include <limits>


#include "AtomicUtils.hpp"
#include "tachyon/memory/MmapRegion.hpp"

template <typename T, size_t Align = 64>
class SPSCRingBuffer {
private:
   static_assert(std::is_trivially_copyable_v<T>);
   struct ProducerData {
      std::atomic<uint64_t> write_index_ = 0;
      size_t cached_read_index_ = 0;
   };
   struct ConsumerData {
      std::atomic<uint64_t> read_index_ = 0;
      size_t cached_write_index_ = 0;
   };
   struct BufferData {
      void* mem_ptr_ = nullptr;
      T* buffer_ = 0;
      size_t cap_ = 0;
      std::atomic<size_t> size_ = 0;
      MmapRegion mmap_region_;
   };
   CacheAligned<ProducerData, Align> producer_;
   CacheAligned<ConsumerData, Align> consumer_;
   CacheAligned<BufferData, Align> buffer_data_;
public:
   explicit SPSCRingBuffer(size_t cap) noexcept {
      buffer_data_->cap_ = cap;
      if (buffer_data_->cap_ == 0) {
         return;
      }
      size_t max_power = size_t{1} << (std::numeric_limits<size_t>::digits - 1);
      if (buffer_data_->cap_ > max_power) {
         buffer_data_->cap_ = 0;
         return;
      }
      buffer_data_->cap_ = std::bit_ceil(buffer_data_->cap_);
      if (buffer_data_->cap_ > std::numeric_limits<size_t>::max() / sizeof(T)) {
         buffer_data_->cap_ = 0;
         return;
      }
      MmapRegion tmp(buffer_data_->cap_ * sizeof(T));
      if (tmp.GetMemory() == nullptr) {
         buffer_data_->cap_ = 0;
         buffer_data_->buffer_ = 0;
         return;
      }
      buffer_data_->mmap_region_ = std::move(tmp);
      buffer_data_->mem_ptr_ = buffer_data_->mmap_region_.GetMemory();
      buffer_data_->buffer_ = static_cast<T*>(buffer_data_->mem_ptr_);
   }

   [[nodiscard]] bool tryPush(const T& data) noexcept {
      if (buffer_data_->cap_ == 0) {
         return false;
      }
      uint64_t write_index = producer_->write_index_.load(std::memory_order_relaxed);
      if (write_index - producer_->cached_read_index_ >= buffer_data_->cap_) {
         uint64_t read_index = consumer_->read_index_.load(std::memory_order_acquire);
         producer_->cached_read_index_ = read_index;
         if (write_index - read_index >= buffer_data_->cap_) {
            return false;
         }
         new (&buffer_data_->buffer_[write_index & (buffer_data_->cap_ - 1)]) T{data};
         producer_->write_index_.store(write_index + 1, std::memory_order_release);
         buffer_data_->size_.fetch_add(1, std::memory_order_relaxed);
         return true;
      }
      new (&buffer_data_->buffer_[write_index & (buffer_data_->cap_ - 1)]) T{data};
      producer_->write_index_.store(write_index + 1, std::memory_order_release);
      buffer_data_->size_.fetch_add(1, std::memory_order_relaxed);
      return true;
   }

   [[nodiscard]] bool tryPop(T& data) noexcept {
      if (buffer_data_->cap_ == 0) {
         return false;
      }
      uint64_t read_index = consumer_->read_index_.load(std::memory_order_relaxed);
      if (consumer_->cached_write_index_ == read_index) {
         uint64_t write_index = producer_->write_index_.load(std::memory_order_acquire);
         consumer_->cached_write_index_ = write_index;
         if (write_index == read_index) {
            return false;
         }
         data = buffer_data_->buffer_[read_index & (buffer_data_->cap_ - 1)];
         consumer_->read_index_.store(read_index + 1, std::memory_order_release);
         buffer_data_->size_.fetch_sub(1, std::memory_order_relaxed);
         return true;
      }
      data = buffer_data_->buffer_[read_index & (buffer_data_->cap_ - 1)];
      consumer_->read_index_.store(read_index + 1, std::memory_order_release);
      buffer_data_->size_.fetch_sub(1, std::memory_order_relaxed);
      return true;
   }

   [[nodiscard]] size_t tryPushBatch(const T* data, size_t n) noexcept {
      if (buffer_data_->cap_ == 0) {
         return 0;
      }
      size_t pushed = 0;
      uint64_t write_index = producer_->write_index_.load(std::memory_order_relaxed);
      if (write_index - producer_->cached_read_index_ >= buffer_data_->cap_) {
         uint64_t read_index = consumer_->read_index_.load(std::memory_order_acquire);
         producer_->cached_read_index_ = read_index;
         for (size_t i = 0; i < n; i++) {
            if (write_index - read_index >= buffer_data_->cap_) {
               producer_->write_index_.store(write_index, std::memory_order_release);
               buffer_data_->size_.fetch_add(pushed, std::memory_order_relaxed);
               return pushed;
            }
            new (&buffer_data_->buffer_[write_index & (buffer_data_->cap_ - 1)]) T{data[i]};
            write_index++;
            pushed++;
         }
         producer_->write_index_.store(write_index, std::memory_order_release);
         buffer_data_->size_.fetch_add(pushed, std::memory_order_relaxed);
         return pushed;
      }
      for (size_t i = 0; i < n; i++) {
         if (write_index - producer_->cached_read_index_ >= buffer_data_->cap_) {
            producer_->write_index_.store(write_index, std::memory_order_release);
            buffer_data_->size_.fetch_add(pushed, std::memory_order_relaxed);
            return pushed;
         }
         new (&buffer_data_->buffer_[write_index & (buffer_data_->cap_ - 1)]) T{data[i]};
         write_index++;
         pushed++;
      }
      producer_->write_index_.store(write_index, std::memory_order_release);
      buffer_data_->size_.fetch_add(pushed, std::memory_order_relaxed);
      return pushed;
   }

   [[nodiscard]] size_t tryPopBatch(T* out, size_t n) noexcept {
      if (buffer_data_->cap_ == 0) {
         return 0;
      }
      size_t popped = 0;
      uint64_t read_index = consumer_->read_index_.load(std::memory_order_relaxed);
      if (consumer_->cached_write_index_ == read_index) {
         uint64_t write_index = producer_->write_index_.load(std::memory_order_acquire);
         consumer_->cached_write_index_ = write_index;
         for (size_t i = 0; i < n; i++) {
            if (write_index == read_index) {
               consumer_->read_index_.store(read_index, std::memory_order_release);
               buffer_data_->size_.fetch_sub(popped, std::memory_order_relaxed);
               return popped;
            }
            out[i] = buffer_data_->buffer_[read_index & (buffer_data_->cap_ - 1)];
            read_index++;
            popped++;
         }
         consumer_->read_index_.store(read_index, std::memory_order_release);
         buffer_data_->size_.fetch_sub(popped, std::memory_order_relaxed);
         return popped;
      }
      for (size_t i = 0; i < n; i++) {
         if (consumer_->cached_write_index_ == read_index) {
            consumer_->read_index_.store(read_index, std::memory_order_release);
            buffer_data_->size_.fetch_sub(popped, std::memory_order_relaxed);
            return popped;
         }
         out[i] = buffer_data_->buffer_[read_index & (buffer_data_->cap_ - 1)];
         read_index++;
         popped++;
      }
      consumer_->read_index_.store(read_index, std::memory_order_release);
      buffer_data_->size_.fetch_sub(popped, std::memory_order_relaxed);
      return popped;
   }

   [[nodiscard]] bool empty() noexcept {
      uint64_t write_index = producer_->write_index_.load(std::memory_order_relaxed);
      uint64_t read_index = consumer_->read_index_.load(std::memory_order_relaxed);
      return write_index == read_index;
   }

   [[nodiscard]] size_t size() const noexcept {
      return buffer_data_->size_.load(std::memory_order_relaxed);
   }

   [[nodiscard]] size_t capacity() const noexcept {
      return buffer_data_->cap_;
   }

   SPSCRingBuffer(const SPSCRingBuffer&) = delete;
   SPSCRingBuffer& operator=(const SPSCRingBuffer&) = delete;
   SPSCRingBuffer(SPSCRingBuffer&&) = delete;
   SPSCRingBuffer& operator=(SPSCRingBuffer&&) = delete;
   ~SPSCRingBuffer() {}
};