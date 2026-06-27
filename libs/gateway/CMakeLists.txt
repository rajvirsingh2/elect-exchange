# ======================================================================
#  libs/gateway — epoll TCP order-entry gateway (header-only, Linux)
# ======================================================================
add_library(exchange_gateway INTERFACE)
add_library(exchange::gateway ALIAS exchange_gateway)

target_include_directories(exchange_gateway
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

target_compile_features(exchange_gateway INTERFACE cxx_std_23)

target_link_libraries(exchange_gateway
  INTERFACE exchange::core exchange::matching exchange::warnings exchange::options)

# --- Unit + integration tests -----------------------------------------
if(EXCHANGE_BUILD_TESTS)
  find_package(Threads REQUIRED)

  add_executable(gateway_tests
    tests/frame_test.cpp
    tests/epoll_server_test.cpp)
  target_link_libraries(gateway_tests
    PRIVATE exchange::gateway GTest::gtest_main Threads::Threads
            exchange::warnings exchange::options)
  gtest_discover_tests(gateway_tests)
endif()
