add_executable(elect_replay main.cpp)
target_link_libraries(elect_replay
  PRIVATE exchange::persistence exchange::warnings exchange::options)
