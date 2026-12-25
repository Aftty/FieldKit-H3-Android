#pragma once

// -setPurgeableState: of a buffer, texture or heap: the state it had, as Metal answers. The runtime never throws contents
// away, so Volatile never turns into Empty by itself; Empty is only what the game set, and is answered back to it, which is
// how it learns that it has to fill the resource again. Up to 0.3.5 every call answered NonVolatile.
//
// The state is kept as an offset from NonVolatile, so memory that starts as zero is a resource as Metal makes it.
// No dependencies: tests/test_hitman/native_logic_test.cpp.

#include <atomic>
#include <cstdint>

namespace machlator::gfx::metal {

enum : uint64_t { kPurgeKeepCurrent = 1, kPurgeNonVolatile = 2, kPurgeVolatile = 3, kPurgeEmpty = 4 };

struct PurgeableState {
    std::atomic<uint8_t> offset{0};  // state - NonVolatile

    PurgeableState() = default;
    // A texture view starts as a copy of its texture's object (tex_new_view); its state is the texture's all the same
    // (setPurgeableState: goes to the parent).
    PurgeableState(const PurgeableState& o) : offset(o.offset.load(std::memory_order_relaxed)) {}
    PurgeableState& operator=(const PurgeableState& o) {
        offset.store(o.offset.load(std::memory_order_relaxed), std::memory_order_relaxed);
        return *this;
    }

    uint64_t get() const { return kPurgeNonVolatile + offset.load(std::memory_order_relaxed); }
    // KeepCurrent only asks; a value Metal does not know changes nothing.
    uint64_t set(uint64_t state) {
        if (state < kPurgeNonVolatile || state > kPurgeEmpty) return get();
        return kPurgeNonVolatile + offset.exchange(static_cast<uint8_t>(state - kPurgeNonVolatile), std::memory_order_relaxed);
    }
};

}  // namespace machlator::gfx::metal
