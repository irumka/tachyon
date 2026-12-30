#pragma once
#include <cstdint>

inline constexpr std::size_t CACHE_LINE_SIZE = 64;
inline constexpr std::size_t PAGE_SIZE = 4096;
inline constexpr std::size_t HUGE_PAGE_SIZE = 2 * 1024 * 1024;
inline constexpr std::size_t MAX_THREADS = 64;

inline constexpr std::size_t SMALL_BLOCK_MAX = 1;
inline constexpr std::size_t MEDIUM_BLOCK_MAX = 1024;
inline constexpr std::size_t HUGE_BLOCK_MAX = 512 * 1024;
