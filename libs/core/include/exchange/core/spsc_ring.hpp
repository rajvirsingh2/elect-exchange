// ======================================================================
//  exchange/core/spsc_ring.hpp
//  Wait-free single-producer / single-consumer bounded ring buffer.
//
//  This is the handoff primitive between pipeline stages (gateway->risk,
//  matching->marketdata, matching->eventlog). Exactly ONE thread may call
//  the producer side (push/emplace) and exactly ONE other thread may call
//  the consumer side (pop). Violating that is UB — by construction there
//  are no CAS loops, so each operation is wait-free (bounded, no retries).
//
//  Design choices (see ADR-0002):
//    * Capacity is a power of two -> index = counter & mask (no modulo).
//    * head_/tail_ live on separate cache lines -> no false sharing
//      between the producer and consumer cores.
//    * Each side caches the other's index (cachedHead_/cachedTail_) so the
//      common case never touches the remote atomic -> far less coherence
//      traffic on the hot path.
//    * Monotonic 64-bit counters (never wrapped); size = tail - head.
//      Unsigned modular arithmetic makes this correct across wrap, and we
//      use the full Capacity (no sacrificed slot).
//    * T must be trivially copyable: slots are a plain array, publish is a
//      store + release fence. No per-element construction on the hot path.
// ======================================================================
#pragma once

#include "exchange/core/types.hpp"   // kCacheLine

#include <atomic>
#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace exchange::core {

template <typename T, std::size_t Capacity>
class SpscRing {
    static_assert(Capacity >= 2, "Capacity must be >= 2");
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");
    static_assert(std::is_trivially_copyable_v<T>,
                  "SpscRing payload must be trivially copyable (hot-path memcpy semantics)");

  public:
    using value_type = T;

    SpscRing() = default;

    // Non-copyable, non-movable: the buffer owns shared state across threads.
    SpscRing(const SpscRing&)            = delete;
    SpscRing& operator=(const SpscRing&) = delete;

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

    // --- Producer side (one thread only) ------------------------------
    [[nodiscard]] bool push(const T& value) noexcept {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        const std::size_t next = tail + 1;

        // Fast path: trust the cached head; only reload the remote atomic
        // when our cache says we *might* be full.
        if (next - cachedHead_ > Capacity) {
            cachedHead_ = head_.load(std::memory_order_acquire);
            if (next - cachedHead_ > Capacity) {
                return false;  // genuinely full
            }
        }

        slots_[tail & kMask] = value;
        // Publish: consumer's acquire-load of tail_ now sees the slot write.
        tail_.store(next, std::memory_order_release);
        return true;
    }

    // In-place construction variant (still trivially-copyable T).
    template <typename... Args>
    [[nodiscard]] bool emplace(Args&&... args) noexcept {
        return push(T{std::forward<Args>(args)...});
    }

    // --- Consumer side (one thread only) ------------------------------
    [[nodiscard]] bool pop(T& out) noexcept {
        const std::size_t head = head_.load(std::memory_order_relaxed);

        if (head == cachedTail_) {
            cachedTail_ = tail_.load(std::memory_order_acquire);
            if (head == cachedTail_) {
                return false;  // genuinely empty
            }
        }

        out = slots_[head & kMask];
        // Release the slot back to the producer's acquire-load of head_.
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

    // --- Observers (approximate under concurrency; exact when quiesced) -
    [[nodiscard]] std::size_t size() const noexcept {
        const std::size_t tail = tail_.load(std::memory_order_acquire);
        const std::size_t head = head_.load(std::memory_order_acquire);
        return tail - head;
    }
    [[nodiscard]] bool empty() const noexcept { return size() == 0; }
    [[nodiscard]] bool full()  const noexcept { return size() == Capacity; }

  private:
    static constexpr std::size_t kMask = Capacity - 1;

    // Producer and consumer indices on dedicated cache lines. The cached
    // counterpart sits next to the index that reads it most often.
    alignas(kCacheLine) std::atomic<std::size_t> tail_{0};   // producer writes
    std::size_t                                  cachedHead_{0};  // producer-local

    alignas(kCacheLine) std::atomic<std::size_t> head_{0};   // consumer writes
    std::size_t                                  cachedTail_{0};  // consumer-local

    alignas(kCacheLine) T slots_[Capacity]{};
};

}  // namespace exchange::core
