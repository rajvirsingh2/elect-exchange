# ======================================================================
#  exchange_options — INTERFACE target for performance/codegen flags.
#  Centralizes arch tuning, LTO, and sanitizer wiring.
# ======================================================================
add_library(exchange_options INTERFACE)
add_library(exchange::options ALIAS exchange_options)

# --- Microarchitecture tuning -----------------------------------------
# -march=native unlocks AVX2/AVX-512, BMI, etc. for the build host.
# Disable for portable/distributable binaries and set an explicit -march.
if(EXCHANGE_ENABLE_NATIVE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(exchange_options INTERFACE -march=native -mtune=native)
endif()

# Frame pointers ON: cheap, and essential for `perf` flame graphs on the
# hot path. The few cycles are worth the observability in an HFT system.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(exchange_options INTERFACE -fno-omit-frame-pointer)
endif()

# --- Link-time optimization (opt-in) ----------------------------------
if(EXCHANGE_ENABLE_LTO)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT _ipo_ok OUTPUT _ipo_msg)
  if(_ipo_ok)
    set_property(TARGET exchange_options
                 PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
  else()
    message(WARNING "LTO requested but not supported: ${_ipo_msg}")
  endif()
endif()

# --- Sanitizers (debug correctness, never in latency builds) ----------
if(EXCHANGE_ENABLE_ASAN AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(exchange_options INTERFACE
                         -fsanitize=address,undefined -fno-sanitize-recover=all)
  target_link_options(exchange_options INTERFACE
                      -fsanitize=address,undefined)
endif()
