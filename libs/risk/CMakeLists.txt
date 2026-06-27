# ======================================================================
#  libs/risk — O(1) pre-trade risk & validation gate (header-only)
# ======================================================================
add_library(exchange_risk INTERFACE)
add_library(exchange::risk ALIAS exchange_risk)

target_include_directories(exchange_risk
  INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>)

target_compile_features(exchange_risk INTERFACE cxx_std_23)

target_link_libraries(exchange_risk
  INTERFACE exchange::core exchange::matching exchange::warnings exchange::options)

# --- Unit tests --------------------------------------------------------
if(EXCHANGE_BUILD_TESTS)
  find_package(Threads REQUIRED)
  add_executable(risk_tests
    tests/risk_engine_test.cpp
    tests/global_credit_test.cpp)
  target_link_libraries(risk_tests
    PRIVATE exchange::risk GTest::gtest_main Threads::Threads
            exchange::warnings exchange::options)
  gtest_discover_tests(risk_tests)
endif()
