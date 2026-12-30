#include "tachyon/core/TSC.hpp"

#include <algorithm>
#include <cpuid.h>
#include <vector>
#include <time.h>

namespace {
    double FrequencyGHz = 0;
}

bool InvariantTSC() {
    unsigned int eax = 0, ebx = 0, ecx = 0, edx = 0;
    if (!__get_cpuid(0x80000007, &eax, &ebx, &ecx, &edx)) {
        return false;
    }
    return (edx >> 8) & 1ULL;
}

double calibrate(int iterations) {
    if (iterations <= 0) {
        return 0;
    }
    std::vector<double> frequency;
    frequency.reserve(static_cast<size_t>(iterations));
    timespec tpBegin{}, tpEnd{};
    timespec delay{};
    delay.tv_sec = 0;
    delay.tv_nsec = 10'000'000;
    for (int i = 0; i < iterations; i++) {
        clock_gettime(CLOCK_MONOTONIC_RAW, &tpBegin);
        uint64_t tscBegin = startMeasurement();

        nanosleep(&delay, nullptr);

        clock_gettime(CLOCK_MONOTONIC_RAW, &tpEnd);
        uint64_t tscEnd = finishMeasurement();

        if (tscEnd < tscBegin) {
            continue;
        }

        const int64_t deltaNs = (static_cast<int64_t>(tpEnd.tv_sec) - tpBegin.tv_sec) * 1'000'000'000LL + (static_cast<int64_t>(tpEnd.tv_nsec) - tpBegin.tv_nsec);
        if (deltaNs <= 0) {
            continue;
        }
        frequency.push_back(static_cast<double>(tscEnd - tscBegin) / static_cast<double>(deltaNs));
    }
    if (frequency.empty()) {
        FrequencyGHz = 0.0;
        return 0;
    }
    std::sort(frequency.begin(), frequency.end());
    FrequencyGHz = frequency[frequency.size() / 2];
    return FrequencyGHz;
}

double frequencyGHz() {
    return FrequencyGHz;
}

uint64_t ticksToNanoseconds(uint64_t ticks) {
    if (FrequencyGHz <= 0.0) {
        return 0;
    }
    return static_cast<uint64_t>(static_cast<double>(ticks) / FrequencyGHz);
}