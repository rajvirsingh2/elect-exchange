# ======================================================================
#  External dependencies via FetchContent (pinned, reproducible)
# ======================================================================
include(FetchContent)

# Don't let dependencies pollute our install/test tree.
set(FETCHCONTENT_QUIET OFF)

# ---------------------------------------------------------------------
#  GoogleTest  (unit testing — TDD core)
# ---------------------------------------------------------------------
if(EXCHANGE_BUILD_TESTS)
  FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.15.2          # pinned release
    GIT_SHALLOW    TRUE
  )
  # Use the same CRT on MSVC; harmless on Linux.
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
  set(INSTALL_GTEST          OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)
endif()

# ---------------------------------------------------------------------
#  Google Benchmark  (micro-benchmarking — latency/throughput)
# ---------------------------------------------------------------------
if(EXCHANGE_BUILD_BENCHMARKS)
  FetchContent_Declare(
    benchmark
    GIT_REPOSITORY https://github.com/google/benchmark.git
    GIT_TAG        v1.9.1           # pinned release
    GIT_SHALLOW    TRUE
  )
  set(BENCHMARK_ENABLE_TESTING        OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_INSTALL        OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_GTEST_TESTS    OFF CACHE BOOL "" FORCE)
  set(BENCHMARK_ENABLE_WERROR         OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(benchmark)
endif()
