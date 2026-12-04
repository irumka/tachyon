#pragma once
#include <cstdint>

inline constexpr std::size_t CACHE_LINE_SIZE = 64;
inline constexpr std::size_t PAGE_SIZE = 4096;
inline constexpr std::size_t HUGE_PAGE_SIZE = 2 * 1024 * 1024;