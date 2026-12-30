#pragma once
#include <atomic>
#include <cstdint>
#include <immintrin.h>
#include <x86intrin.h>

__attribute__((always_inline)) inline unsigned long long startMeasurement() noexcept {
    _mm_lfence();
    unsigned long long tsc = __rdtsc();
    _mm_lfence();
    return tsc;
}

__attribute__((always_inline)) inline unsigned long long finishMeasurement() noexcept {
    unsigned int aux = 0;
    unsigned long long tsc = __rdtscp(&aux);
    _mm_lfence();
    return tsc;
}

uint64_t ticksToNanoseconds(uint64_t ticks);
double calibrate(int iterations);
bool InvariantTSC();
double frequencyGHz();