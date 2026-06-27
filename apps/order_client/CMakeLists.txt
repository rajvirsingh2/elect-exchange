add_executable(order_client main.cpp)
target_link_libraries(order_client
  PRIVATE exchange::server exchange::gateway exchange::warnings exchange::options)
