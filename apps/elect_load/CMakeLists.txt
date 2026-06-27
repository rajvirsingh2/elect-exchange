add_executable(elect_load main.cpp)
target_link_libraries(elect_load
  PRIVATE exchange::server exchange::gateway exchange::warnings exchange::options)
