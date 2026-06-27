// ======================================================================
//  exchange/core/flat_hash_index.hpp
//  Fixed-capacity open-addressing hash index: OrderId (u64) -> slot (u32).
//  Replaces std::unordered_map on the matching hot path (ADR-0015): no
//  per-op allocation, no pointer chasing — one contiguous array probed
//  linearly. Deletion is backward-shift (no tombstones), so probe chains
//  stay tight under heavy churn (cancels/fills).
//
//  Capacity is a power of two and must exceed the peak live entry count;
//  keep the load factor <= 0.5 (the book sizes it at next_pow2(MaxOrders*2)).
// ======================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace exchange::core {

template <std::size_t Capacity>
class FlatHashIndex {
    static_assert(Capacity >= 2, "Capacity must be >= 2");
    static_assert((Capacity & (Capacity - 1)) == 0, "Capacity must be a power of two");

  public:
    static constexpr std::uint32_t kNil = 0xFFFF'FFFFu;   // "not found" / empty slot

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

    // Returns the stored slot for `key`, or kNil if absent.
    [[nodiscard]] std::uint32_t find(std::uint64_t key) const noexcept {
        std::size_t i = hash(key) & kMask;
        while (buckets_[i].used) {
            if (buckets_[i].key == key) return buckets_[i].val;
            i = (i + 1) & kMask;
        }
        return kNil;
    }

    // Insert (key -> val). Updates in place if key exists; returns true if a
    // new entry was added. Caller guarantees load stays below capacity.
    bool insert(std::uint64_t key, std::uint32_t val) noexcept {
        std::size_t i = hash(key) & kMask;
        while (buckets_[i].used) {
            if (buckets_[i].key == key) { buckets_[i].val = val; return false; }
            i = (i + 1) & kMask;
        }
        buckets_[i] = Bucket{key, val, true};
        ++size_;
        return true;
    }

    // Remove `key`. Returns true if it was present.
    bool erase(std::uint64_t key) noexcept {
        std::size_t i = hash(key) & kMask;
        while (buckets_[i].used) {
            if (buckets_[i].key == key) { removeAt(i); return true; }
            i = (i + 1) & kMask;
        }
        return false;
    }

    [[nodiscard]] std::size_t size()  const noexcept { return size_; }
    [[nodiscard]] bool        empty() const noexcept { return size_ == 0; }

  private:
    static constexpr std::size_t kMask = Capacity - 1;

    struct Bucket {
        std::uint64_t key{0};
        std::uint32_t val{0};
        bool          used{false};
    };

    // splitmix64 finalizer: cheap, strong avalanche -> few collisions.
    static std::uint64_t hash(std::uint64_t x) noexcept {
        x += 0x9E37'79B9'7F4A'7C15ull;
        x = (x ^ (x >> 30)) * 0xBF58'476D'1CE4'E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D0'49BB'1331'11EBull;
        return x ^ (x >> 31);
    }

    // Backward-shift deletion: fill the hole at i with any later entry whose
    // ideal bucket is not cyclically within (i, j], preserving probe chains.
    void removeAt(std::size_t i) noexcept {
        std::size_t j = i;
        for (;;) {
            j = (j + 1) & kMask;
            if (!buckets_[j].used) break;
            const std::size_t k = hash(buckets_[j].key) & kMask;
            const bool kInIJ = (i <= j) ? (i < k && k <= j) : (i < k || k <= j);
            if (kInIJ) continue;           // keep buckets_[j] where it is
            buckets_[i] = buckets_[j];     // move it into the hole
            i = j;
        }
        buckets_[i] = Bucket{};            // empty the final hole
        --size_;
    }

    std::array<Bucket, Capacity> buckets_{};
    std::size_t                  size_{0};
};

// Smallest power of two >= n (>= 2). Use to size the index from MaxOrders.
[[nodiscard]] constexpr std::size_t nextPow2AtLeast(std::size_t n) noexcept {
    std::size_t p = 2;
    while (p < n) p <<= 1;
    return p;
}

}  // namespace exchange::core
