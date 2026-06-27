// ======================================================================
//  exchange/runtime/mpmc_matching_worker.hpp
//  DEPRECATED shim. The multi-producer ingress worker is now just the
//  ring-parameterized MatchingWorker with an MpmcRing — see the
//  `MpmcMatchingWorker` alias in matching_worker.hpp (ADR-0013). Kept only
//  so existing includes keep compiling; prefer the canonical header.
// ======================================================================
#pragma once

#include "exchange/runtime/matching_worker.hpp"   // defines MpmcMatchingWorker alias
