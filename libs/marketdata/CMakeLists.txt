# ======================================================================
#  libs/marketdata — L1/L2/VWAP market-data aggregator (header-only)
# ======================================================================
add_library(exchange_marketdata INTERFACE)
add_library(exchange::marketdata ALIAS exchange_marketdata)

target_include_directories(exchange_marketdata
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

target_compile_features(exchange_marketdata INTERFACE cxx_std_23)

target_link_libraries(exchange_marketdata
  INTERFACE exchange::core exchange::warnings exchange::options)

# --- Unit tests --------------------------------------------------------
if(EXCHANGE_BUILD_TESTS)
  add_executable(marketdata_tests tests/market_data_test.cpp)
  target_link_libraries(marketdata_tests
    PRIVATE exchange::marketdata GTest::gtest_main
            exchange::warnings exchange::options)
  gtest_discover_tests(marketdata_tests)
endif()
