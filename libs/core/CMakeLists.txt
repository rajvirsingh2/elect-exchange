# ======================================================================
#  libs/core — foundational domain types (header-only for now)
# ======================================================================
add_library(exchange_core INTERFACE)
add_library(exchange::core ALIAS exchange_core)

target_include_directories(exchange_core
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

target_compile_features(exchange_core INTERFACE cxx_std_23)

# Carry warnings/options to consumers' compile of core headers.
target_link_libraries(exchange_core
  INTERFACE exchange::warnings exchange::options)

# --- Unit tests --------------------------------------------------------
if(EXCHANGE_BUILD_TESTS)
  find_package(Threads REQUIRED)   # SPSC concurrency test spawns threads

  add_executable(core_tests
    tests/types_test.cpp
    tests/spsc_ring_test.cpp
    tests/mpmc_ring_test.cpp
    tests/flat_hash_index_test.cpp)
  target_link_libraries(core_tests
    PRIVATE exchange::core GTest::gtest_main Threads::Threads
            exchange::warnings exchange::options)
  gtest_discover_tests(core_tests)
endif()
