# ======================================================================
#  libs/matching — single-symbol price-time order book (header-only)
# ======================================================================
add_library(exchange_matching INTERFACE)
add_library(exchange::matching ALIAS exchange_matching)

target_include_directories(exchange_matching
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

target_compile_features(exchange_matching INTERFACE cxx_std_23)

target_link_libraries(exchange_matching
  INTERFACE exchange::core exchange::warnings exchange::options)

# --- Unit tests --------------------------------------------------------
if(EXCHANGE_BUILD_TESTS)
  add_executable(matching_tests tests/order_book_test.cpp)
  target_link_libraries(matching_tests
    PRIVATE exchange::matching GTest::gtest_main
            exchange::warnings exchange::options)
  gtest_discover_tests(matching_tests)
endif()
