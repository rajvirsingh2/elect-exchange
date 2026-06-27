// ======================================================================
//  exchange/runtime/affinity.hpp
//  Thread CPU pinning. In production the matching thread is pinned to an
//  isolated core (isolcpus/nohz_full) so it never migrates or contends —
//  the single biggest source of tail-latency jitter. Best-effort: returns
//  false if the platform/CPU set won't allow it (e.g. a constrained
//  container), so callers can proceed unpinned.
// ======================================================================
#pragma once

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

namespace exchange::runtime {

// Pin the calling thread to a single logical core. core < 0 is a no-op.
[[nodiscard]] inline bool pinCurrentThread(int core) noexcept {
#if defined(__linux__)
    if (core < 0) return false;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(static_cast<unsigned>(core), &set);
    return ::pthread_setaffinity_np(::pthread_self(), sizeof(set), &set) == 0;
#else
    (void)core;
    return false;
#endif
}

// Hint to the CPU that we're in a spin-wait — yields the pipeline so the
// sibling hyperthread can run and reduces power/contention. No-op off x86.
inline void cpuRelax() noexcept {
#if defined(__x86_64__) || defined(__i386__)
    __builtin_ia32_pause();
#endif
}

}  // namespace exchange::runtime
