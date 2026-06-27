# ======================================================================
#  benchmarks — Google Benchmark micro-benchmarks
#  Build with the `bench` preset (Release + native + LTO) for real numbers.
# ======================================================================
add_executable(core_bench core_bench.cpp)
target_link_libraries(core_bench
  PRIVATE exchange::core benchmark::benchmark_main
          exchange::warnings exchange::options)

add_executable(matching_bench matching_bench.cpp)
target_link_libraries(matching_bench
  PRIVATE exchange::matching benchmark::benchmark_main
          exchange::warnings exchange::options)

add_executable(runtime_bench runtime_bench.cpp)
target_link_libraries(runtime_bench
  PRIVATE exchange::runtime benchmark::benchmark_main
          exchange::warnings exchange::options)
