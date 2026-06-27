# binary named elect_gateway to avoid clashing with the exchange_gateway lib target
add_executable(elect_gateway main.cpp)
find_package(Threads REQUIRED)
target_link_libraries(elect_gateway
  PRIVATE exchange::runtime Threads::Threads exchange::warnings exchange::options)
