# ======================================================================
#  exchange_warnings — INTERFACE target carrying a strict warning set.
#  Link it PRIVATE into every first-party target.
# ======================================================================
add_library(exchange_warnings INTERFACE)
add_library(exchange::warnings ALIAS exchange_warnings)

set(_gcc_clang_warnings
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow                 # variable shadowing -> subtle HFT bugs
    -Wconversion             # implicit numeric conversions (price/qty safety)
    -Wsign-conversion
    -Wcast-align             # misaligned casts hurt on hot path
    -Wnon-virtual-dtor
    -Woverloaded-virtual
    -Wold-style-cast
    -Wnull-dereference
    -Wdouble-promotion
    -Wformat=2
)

set(_msvc_warnings /W4 /permissive-)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(exchange_warnings INTERFACE ${_gcc_clang_warnings})
elseif(MSVC)
  target_compile_options(exchange_warnings INTERFACE ${_msvc_warnings})
endif()
