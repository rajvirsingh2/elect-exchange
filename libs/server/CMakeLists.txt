# ======================================================================
#  libs/server — wire <-> engine bridge (header-only); the capstone seam
#  Target named exchange_server_lib to avoid clashing with the
#  apps/exchange_server executable; consumers use the alias exchange::server.
# ======================================================================
add_library(exchange_server_lib INTERFACE)
add_library(exchange::server ALIAS exchange_server_lib)

target_include_directories(exchange_server_lib
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

target_compile_features(exchange_server_lib INTERFACE cxx_std_23)

target_link_libraries(exchange_server_lib
  INTERFACE exchange::engine exchange::gateway
            exchange::warnings exchange::options)

# --- Unit + full-stack loopback tests ---------------------------------
if(EXCHANGE_BUILD_TESTS)
  find_package(Threads REQUIRED)
  add_executable(server_tests
    tests/order_entry_test.cpp
    tests/order_cli_test.cpp)
  target_link_libraries(server_tests
    PRIVATE exchange::server GTest::gtest_main Threads::Threads
            exchange::warnings exchange::options)
  gtest_discover_tests(server_tests)
endif()
