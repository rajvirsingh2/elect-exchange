# ======================================================================
#  libs/runtime — threading layer: pinned matching worker + SPSC seams
# ======================================================================
add_library(exchange_runtime INTERFACE)
add_library(exchange::runtime ALIAS exchange_runtime)

target_include_directories(exchange_runtime
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

target_compile_features(exchange_runtime INTERFACE cxx_std_23)

find_package(Threads REQUIRED)
target_link_libraries(exchange_runtime
  INTERFACE exchange::core exchange::engine exchange::gateway exchange::server
            Threads::Threads exchange::warnings exchange::options)

# --- Tests -------------------------------------------------------------
if(EXCHANGE_BUILD_TESTS)
  add_executable(runtime_tests
    tests/matching_worker_test.cpp
    tests/threaded_exchange_test.cpp
    tests/mpmc_ingress_test.cpp
    tests/sharded_matcher_test.cpp)
  target_link_libraries(runtime_tests
    PRIVATE exchange::runtime GTest::gtest_main
            exchange::warnings exchange::options)
  gtest_discover_tests(runtime_tests)
endif()
