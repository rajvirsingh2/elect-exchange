# ======================================================================
#  libs/persistence — append-only binary event log (header-only)
# ======================================================================
add_library(exchange_persistence INTERFACE)
add_library(exchange::persistence ALIAS exchange_persistence)

target_include_directories(exchange_persistence
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

target_compile_features(exchange_persistence INTERFACE cxx_std_23)

target_link_libraries(exchange_persistence
  INTERFACE exchange::core exchange::warnings exchange::options)

# --- Unit tests (also exercise OrderBook -> log integration) ----------
if(EXCHANGE_BUILD_TESTS)
  add_executable(persistence_tests
    tests/event_log_test.cpp
    tests/replay_summary_test.cpp)
  target_link_libraries(persistence_tests
    PRIVATE exchange::persistence exchange::matching GTest::gtest_main
            exchange::warnings exchange::options)
  gtest_discover_tests(persistence_tests)
endif()
