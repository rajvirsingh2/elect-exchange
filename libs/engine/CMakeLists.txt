# ======================================================================
#  libs/engine — single-shard orchestrator wiring all stages (header-only)
# ======================================================================
add_library(exchange_engine INTERFACE)
add_library(exchange::engine ALIAS exchange_engine)

target_include_directories(exchange_engine
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

target_compile_features(exchange_engine INTERFACE cxx_std_23)

target_link_libraries(exchange_engine
  INTERFACE exchange::core exchange::matching exchange::risk
            exchange::persistence exchange::marketdata
            exchange::warnings exchange::options)

# --- Unit tests --------------------------------------------------------
if(EXCHANGE_BUILD_TESTS)
  add_executable(engine_tests tests/engine_test.cpp)
  target_link_libraries(engine_tests
    PRIVATE exchange::engine GTest::gtest_main
            exchange::warnings exchange::options)
  gtest_discover_tests(engine_tests)
endif()
