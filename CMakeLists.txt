# ======================================================================
#  Elect Exchange — ultra-low-latency electronic trading exchange
#  Root build configuration
# ======================================================================
cmake_minimum_required(VERSION 3.24)

project(elect_exchange
        VERSION     0.0.1
        DESCRIPTION "Sub-microsecond electronic trading exchange"
        LANGUAGES   CXX)

# --- Guard against in-source builds -----------------------------------
if(PROJECT_SOURCE_DIR STREQUAL PROJECT_BINARY_DIR)
  message(FATAL_ERROR "In-source builds are forbidden. Use: cmake --preset dev")
endif()

# --- Global language standard -----------------------------------------
set(CMAKE_CXX_STANDARD          23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS        OFF)   # no GNU extensions: portable -std=c++23

# Export compile_commands.json for clangd / clang-tidy / IDE tooling.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Put all artifacts in predictable locations.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# --- Project-wide options ---------------------------------------------
option(EXCHANGE_BUILD_TESTS      "Build unit tests (GoogleTest)"         ON)
option(EXCHANGE_BUILD_BENCHMARKS "Build micro-benchmarks (Google Bench)" ON)
option(EXCHANGE_ENABLE_NATIVE    "Compile with -march=native"            ON)
option(EXCHANGE_ENABLE_LTO       "Enable link-time optimization"         OFF)
option(EXCHANGE_ENABLE_ASAN      "Enable AddressSanitizer (debug only)"  OFF)

list(APPEND CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/cmake)

include(CompilerWarnings)   # interface target: exchange_warnings
include(CompilerOptions)    # interface target: exchange_options (arch/lto/san)
include(Dependencies)       # FetchContent: GoogleTest + Google Benchmark

# --- Test harness ------------------------------------------------------
# Must come BEFORE the component subdirectories: include(GoogleTest) is what
# provides gtest_discover_tests(), which the modules call at configure time.
if(EXCHANGE_BUILD_TESTS)
  enable_testing()
  include(GoogleTest)
endif()

# --- Component libraries (decoupled targets) --------------------------
add_subdirectory(libs/core)
add_subdirectory(libs/persistence)
add_subdirectory(libs/matching)
add_subdirectory(libs/risk)
add_subdirectory(libs/marketdata)
add_subdirectory(libs/engine)
add_subdirectory(libs/gateway)
add_subdirectory(libs/server)
add_subdirectory(libs/runtime)

# --- Executables ------------------------------------------------------
add_subdirectory(apps/exchange_server)
add_subdirectory(apps/exchange_gateway)
add_subdirectory(apps/order_client)
add_subdirectory(apps/elect_replay)
add_subdirectory(apps/elect_load)
add_subdirectory(apps/elect_watch)

# --- Benchmarks -------------------------------------------------------
if(EXCHANGE_BUILD_BENCHMARKS)
  add_subdirectory(benchmarks)
endif()

message(STATUS "=====================================================")
message(STATUS " ${PROJECT_NAME} ${PROJECT_VERSION}")
message(STATUS "  C++ standard      : ${CMAKE_CXX_STANDARD}")
message(STATUS "  Build type        : ${CMAKE_BUILD_TYPE}")
message(STATUS "  Tests             : ${EXCHANGE_BUILD_TESTS}")
message(STATUS "  Benchmarks        : ${EXCHANGE_BUILD_BENCHMARKS}")
message(STATUS "  -march=native     : ${EXCHANGE_ENABLE_NATIVE}")
message(STATUS "=====================================================")
