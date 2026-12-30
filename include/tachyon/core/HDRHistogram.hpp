#pragma once

#include <cstdint>
#include <hdr/hdr_histogram.h>

class HDRHistogram {
    hdr_histogram* histogram_ = nullptr;
    uint64_t overflowCount_ = 0;
public:
    HDRHistogram(int64_t lowestDiscernibleValue = 1, int64_t highestTrackableValue = 60'000'000'000LL, int significantFigures = 3) noexcept {
        hdr_init(lowestDiscernibleValue, highestTrackableValue, significantFigures, &histogram_);
    }

    ~HDRHistogram() noexcept {
        if (histogram_ != nullptr) {
            hdr_close(histogram_);
        }
    }

    HDRHistogram(const HDRHistogram&) = delete;
    HDRHistogram& operator=(const HDRHistogram&) = delete;

    HDRHistogram(HDRHistogram&& other) noexcept : histogram_(other.histogram_), overflowCount_(other.overflowCount_) {
        other.histogram_ = nullptr;
        other.overflowCount_ = 0;
    }

    HDRHistogram& operator=(HDRHistogram&& other) noexcept {
        if (this != &other) {
            if (histogram_ != nullptr) {
                hdr_close(histogram_);
            }
            histogram_ = other.histogram_;
            overflowCount_ = other.overflowCount_;
            other.histogram_ = nullptr;
            other.overflowCount_ = 0;
        }
        return *this;
    }

    [[nodiscard]] bool isValid() const noexcept {
        return histogram_ != nullptr;
    }

    bool record(int64_t value) noexcept {
        bool ok = hdr_record_value(histogram_, value);
        if (!ok) {
            ++overflowCount_;
        }
        return ok;
    }

    bool recordCorrected(int64_t value, int64_t expectedInterval) noexcept {
        bool ok = hdr_record_corrected_value(histogram_, value, expectedInterval);
        if (!ok) {
            ++overflowCount_;
        }
        return ok;
    }

    void reset() noexcept {
        hdr_reset(histogram_);
        overflowCount_ = 0;
    }

    int64_t merge(const HDRHistogram& other) noexcept {
        int64_t dropped = hdr_add(histogram_, other.histogram_);
        overflowCount_ += other.overflowCount_ + static_cast<uint64_t>(dropped);
        return dropped;
    }

    [[nodiscard]] int64_t percentile(double p) const noexcept {
        return hdr_value_at_percentile(histogram_, p);
    }

    [[nodiscard]] int64_t min() const noexcept {
        return hdr_min(histogram_);
    }

    [[nodiscard]] int64_t max() const noexcept {
        return hdr_max(histogram_);
    }

    [[nodiscard]] double mean() const noexcept {
        return hdr_mean(histogram_);
    }

    [[nodiscard]] double stddev() const noexcept {
        return hdr_stddev(histogram_);
    }

    [[nodiscard]] int64_t totalCount() const noexcept {
        return histogram_->total_count;
    }

    [[nodiscard]] uint64_t overflowCount() const noexcept {
        return overflowCount_;
    }

    [[nodiscard]] hdr_histogram* raw() noexcept {
        return histogram_;
    }

    [[nodiscard]] const hdr_histogram* raw() const noexcept {
        return histogram_;
    }
};
