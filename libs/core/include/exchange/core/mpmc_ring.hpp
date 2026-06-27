// ======================================================================
//  exchange/core/mpmc_ring.hpp
//  Bounded lock-free multi-producer / multi-consumer queue (Vyukov).
//
//  Where SpscRing (ADR-0002) handles a 1:1 stage edge, this handles genuine
//  fan-in: N gateway threads enqueueing onto ONE matching thread's intake
//  (the ingress aggregator, ADR-0012). Each cell carries a sequence number;
//  producers and consumers CAS a shared position and use the per-cell
//  sequence to claim a slot without locks. Not wait-free (CAS may retry
//  under contention) but lock-free and allocation-free.
//
//  Reference: Dmitry Vyukov's bounded MPMC queue.
// ======================================================================
#pragma once

#include "exchange/core/types.hpp"   // kCacheLine

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace exchange::core {

template <typename T, std::size_t Capacity>
class MpmcRing {
    static_assert(Capacity >= 2, "Capacity must be >= 2");
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
    static_assert(std::is_trivially_copyable_v<T>,
                  "MpmcRing payload must be trivially copyable");

  public:
    using value_type = T;

    MpmcRing() noexcept {
        for (std::size_t i = 0; i < Capacity; ++i) {
            cells_[i].seq.store(i, std::memory_order_relaxed);
        }
        enqueuePos_.store(0, std::memory_order_relaxed);
        dequeuePos_.store(0, std::memory_order_relaxed);
    }

    MpmcRing(const MpmcRing&)            = delete;
    MpmcRing& operator=(const MpmcRing&) = delete;

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

    // Any producer thread. Returns false if the ring is full.
    [[nodiscard]] bool push(const T& value) noexcept {
        Cell*       cell;
        std::size_t pos = enqueuePos_.load(std::memory_order_relaxed);
        for (;;) {
            cell = &cells_[pos & kMask];
            const std::size_t seq = cell->seq.load(std::memory_order_acquire);
            const auto dif = static_cast<std::intptr_t>(seq) - static_cast<std::intptr_t>(pos);
            if (dif == 0) {
                // Slot is free and ours to claim if we win the CAS.
                if (enqueuePos_.compare_exchange_weak(pos, pos + 1,
                                                      std::memory_order_relaxed)) {
                    break;
                }
            } else if (dif < 0) {
                return false;  // producer lapped the consumer: full
            } else {
                pos = enqueuePos_.load(std::memory_order_relaxed);  // someone else took it
            }
        }
        cell->data = value;
        cell->seq.store(pos + 1, std::memory_order_release);  // publish to consumers
        return true;
    }

    // Any consumer thread. Returns false if the ring is empty.
    [[nodiscard]] bool pop(T& out) noexcept {
        Cell*       cell;
        std::size_t pos = dequeuePos_.load(std::memory_order_relaxed);
        for (;;) {
            cell = &cells_[pos & kMask];
            const std::size_t seq = cell->seq.load(std::memory_order_acquire);
            const auto dif =
                static_cast<std::intptr_t>(seq) - static_cast<std::intptr_t>(pos + 1);
            if (dif == 0) {
                if (dequeuePos_.compare_exchange_weak(pos, pos + 1,
                                                      std::memory_order_relaxed)) {
                    break;
                }
            } else if (dif < 0) {
                return false;  // empty
            } else {
                pos = dequeuePos_.load(std::memory_order_relaxed);
            }
        }
        out = cell->data;
        // Re-arm the slot for the producer one lap ahead.
        cell->seq.store(pos + kMask + 1, std::memory_order_release);
        return true;
    }

    // Approximate size (exact only when quiesced).
    [[nodiscard]] std::size_t size() const noexcept {
        const std::size_t e = enqueuePos_.load(std::memory_order_acquire);
        const std::size_t d = dequeuePos_.load(std::memory_order_acquire);
        return e - d;
    }

  private:
    static constexpr std::size_t kMask = Capacity - 1;

    struct Cell {
        std::atomic<std::size_t> seq;
        T                        data;
    };

    // Positions on their own cache lines: producers hammer enqueuePos_,
    // consumers hammer dequeuePos_ -> keep them off each other's lines.
    alignas(kCacheLine) std::atomic<std::size_t> enqueuePos_{0};
    alignas(kCacheLine) std::atomic<std::size_t> dequeuePos_{0};
    alignas(kCacheLine) Cell cells_[Capacity]{};
};

}  // namespace exchange::core
