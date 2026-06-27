add_executable(elect_watch main.cpp)
target_link_libraries(elect_watch
  PRIVATE exchange::server exchange::gateway exchange::warnings exchange::options)
