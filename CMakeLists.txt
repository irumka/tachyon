cmake_minimum_required(VERSION 4.3)
project(tachyon LANGUAGES CXX)

option(TACHYON_BUILD_TESTS "Build tests" ON)
option(TACHYON_BUILD_BENCHMARKS "Build benchmarks" ON)

include(cmake/CompilerWarnings.cmake)
include(cmake/Dependencies.cmake)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(tachyon
        main.cpp
        include/tachyon/memory/PoolAllocator.hpp
        include/tachyon/memory/ObjectPool.hpp
        include/tachyon/memory/UniquePtr.hpp
        include/tachyon/memory/MallocBuffer.hpp
        include/tachyon/core/Result.hpp
        include/tachyon/core/Compiler.hpp
        include/tachyon/core/Constants.hpp
        include/tachyon/memory/MmapRegion.hpp
        include/tachyon/memory/Arena.hpp
        include/tachyon/memory/MultiPool.hpp
)

target_include_directories(tachyon PRIVATE include)
target_link_libraries(tachyon PRIVATE tachyon_warnings)

if(TACHYON_BUILD_TESTS)
    enable_testing()
    include(GoogleTest)

    add_executable(tachyon_unit_tests
            tests/unit/memory/MallocBufferTest.cpp
            tests/unit/memory/UniquePtrTest.cpp
            tests/unit/memory/MmapRegionTest.cpp
            tests/unit/memory/PoolAllocatorTest.cpp
            tests/unit/memory/ObjectPoolTest.cpp
            tests/unit/memory/ArenaTest.cpp
            tests/unit/memory/MultiPoolTest.cpp
    )

    target_include_directories(tachyon_unit_tests PRIVATE include)
    target_link_libraries(tachyon_unit_tests
            PRIVATE
            tachyon_warnings
            GTest::gtest_main
    )
    gtest_discover_tests(tachyon_unit_tests)

    add_executable(tachyon_property_tests
            tests/property/PoolAllocatorPropertyTest.cpp
    )

    target_include_directories(tachyon_property_tests PRIVATE include)
    target_link_libraries(tachyon_property_tests
            PRIVATE
            tachyon_warnings
            GTest::gtest_main
    )
    gtest_discover_tests(tachyon_property_tests)
endif()

if(TACHYON_BUILD_BENCHMARKS)
    if(NOT TARGET benchmark::benchmark_main)
        message(FATAL_ERROR
                "Google Benchmark was not found. Check cmake/Dependencies.cmake."
        )
    endif()

    add_executable(tachyon_bench_memory
            bench/memory/BenchMemory.cpp
    )

    target_include_directories(tachyon_bench_memory PRIVATE
            include
            include/tachyon/memory
    )

    target_link_libraries(tachyon_bench_memory
            PRIVATE
            tachyon_warnings
            benchmark::benchmark_main
    )
endif()