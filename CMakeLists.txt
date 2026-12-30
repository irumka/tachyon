cmake_minimum_required(VERSION 4.3)

project(tachyon LANGUAGES CXX)

option(TACHYON_BUILD_TESTS "Build tests" ON)
option(TACHYON_BUILD_BENCHMARKS "Build benchmarks" ON)

if(TACHYON_BUILD_TESTS)
    enable_testing()
endif()

include(cmake/CompilerWarnings.cmake)
include(cmake/Dependencies.cmake)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(tachyon
        include/tachyon/memory/PoolAllocator.hpp
        include/tachyon/memory/ObjectPool.hpp
        include/tachyon/memory/UniquePtr.hpp
        include/tachyon/memory/MallocBuffer.hpp
        include/tachyon/core/Result.hpp
        include/tachyon/core/Compiler.hpp
        include/tachyon/core/Constants.hpp
        include/tachyon/core/HDRHistogram.hpp
        include/tachyon/memory/MmapRegion.hpp
        include/tachyon/memory/Arena.hpp
        include/tachyon/memory/MultiPool.hpp
        src/concurrent/AtomicUtils.cpp
        include/tachyon/concurrent/AtomicUtils.hpp
        include/tachyon/core/TSC.hpp
        src/core/TSC.cpp
        include/tachyon/concurrent/SPSCRingBuffer.hpp
        include/tachyon/concurrent/EBR.hpp
        include/tachyon/concurrent/TreiberStack.hpp
        include/tachyon/concurrent/TreiberStackNaive.hpp
        include/tachyon/concurrent/MSQueue.hpp
        include/tachyon/concurrent/MPMCRingBuffer.hpp
        include/tachyon/concurrent/FAAQueue.hpp
        include/tachyon/concurrent/SeqLock.hpp
        include/tachyon/concurrent/ThreadSavePool.hpp
)

target_include_directories(tachyon
        PUBLIC
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(tachyon
        PUBLIC
        hdr_histogram_static
        PRIVATE
        tachyon_warnings
)

add_executable(tachyon_app
        main.cpp
)

target_link_libraries(tachyon_app
        PRIVATE
        tachyon
        tachyon_warnings
)

if(TACHYON_BUILD_TESTS)

    if(NOT TARGET GTest::gtest_main)
        message(FATAL_ERROR
                "GoogleTest was not found. Check cmake/Dependencies.cmake."
        )
    endif()

    include(GoogleTest)

    set(TACHYON_UNIT_TEST_SOURCES
            tests/unit/memory/MallocBufferTest.cpp
            tests/unit/memory/UniquePtrTest.cpp
            tests/unit/memory/MmapRegionTest.cpp
            tests/unit/memory/PoolAllocatorTest.cpp
            tests/unit/memory/ObjectPoolTest.cpp
            tests/unit/memory/ArenaTest.cpp
            tests/unit/memory/MultiPoolTest.cpp
            tests/unit/concurrent/TSCTest.cpp
            tests/unit/concurrent/HDRHistogramTest.cpp
            tests/unit/concurrent/SPSCRingBufferTest.cpp
            tests/unit/concurrent/EBRTest.cpp
            tests/unit/concurrent/TreiberStackTest.cpp
            tests/unit/concurrent/QueuesTest.cpp
            tests/unit/concurrent/SeqLockTest.cpp
            tests/unit/concurrent/ThreadSavePoolTest.cpp
    )

    add_executable(tachyon_unit_tests
            ${TACHYON_UNIT_TEST_SOURCES}
    )

    target_link_libraries(tachyon_unit_tests
            PRIVATE
            tachyon
            tachyon_warnings
            GTest::gtest_main
    )

    target_include_directories(tachyon_unit_tests
            PRIVATE
            ${PROJECT_SOURCE_DIR}/include
    )

    gtest_add_tests(
            TARGET tachyon_unit_tests
            SOURCES ${TACHYON_UNIT_TEST_SOURCES}
            TEST_PREFIX "unit."
    )

    set(TACHYON_PROPERTY_TEST_SOURCES
            tests/property/PoolAllocatorPropertyTest.cpp
    )

    add_executable(tachyon_property_tests
            ${TACHYON_PROPERTY_TEST_SOURCES}
    )

    target_link_libraries(tachyon_property_tests
            PRIVATE
            tachyon
            tachyon_warnings
            GTest::gtest_main
    )

    target_include_directories(tachyon_property_tests
            PRIVATE
            ${PROJECT_SOURCE_DIR}/include
    )

    gtest_add_tests(
            TARGET tachyon_property_tests
            SOURCES ${TACHYON_PROPERTY_TEST_SOURCES}
            TEST_PREFIX "property."
    )

    set(TACHYON_STRESS_TEST_SOURCES
            tests/stress/LinearizabilityTest.cpp
            tests/stress/ConcurrentStressTest.cpp
    )

    add_executable(tachyon_stress_tests
            ${TACHYON_STRESS_TEST_SOURCES}
    )

    target_link_libraries(tachyon_stress_tests
            PRIVATE
            tachyon
            tachyon_warnings
            GTest::gtest_main
    )

    target_include_directories(tachyon_stress_tests
            PRIVATE
            ${PROJECT_SOURCE_DIR}/include
            ${PROJECT_SOURCE_DIR}/tests/stress
    )

    gtest_add_tests(
            TARGET tachyon_stress_tests
            SOURCES ${TACHYON_STRESS_TEST_SOURCES}
            TEST_PREFIX "stress."
    )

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

    target_include_directories(tachyon_bench_memory
            PRIVATE
            ${PROJECT_SOURCE_DIR}/include
    )

    target_link_libraries(tachyon_bench_memory
            PRIVATE
            tachyon
            tachyon_warnings
            benchmark::benchmark_main
    )

    add_executable(tachyon_bench_concurrent
            bench/concurrent/BenchConcurrent.cpp
    )

    target_include_directories(tachyon_bench_concurrent
            PRIVATE
            ${PROJECT_SOURCE_DIR}/include
    )

    target_link_libraries(tachyon_bench_concurrent
            PRIVATE
            tachyon
            tachyon_warnings
            mimalloc-static
    )

    add_executable(tachyon_bench_allocators
            bench/concurrent/BenchAllocators.cpp
    )

    target_include_directories(tachyon_bench_allocators
            PRIVATE
            ${PROJECT_SOURCE_DIR}/include
    )

    target_link_libraries(tachyon_bench_allocators
            PRIVATE
            tachyon
            tachyon_warnings
            mimalloc-static
    )

endif()