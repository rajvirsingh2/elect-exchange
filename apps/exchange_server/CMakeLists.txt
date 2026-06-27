# ======================================================================
#  apps/exchange_server — in-process demo driver for the Engine pipeline
# ======================================================================
add_executable(exchange_server main.cpp)
target_link_libraries(exchange_server
  PRIVATE exchange::engine exchange::warnings exchange::options)
