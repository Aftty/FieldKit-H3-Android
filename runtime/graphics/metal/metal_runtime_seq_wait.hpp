#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>

// Threads that wait on one condition variable until a counter of finished submissions reaches a number of theirs, and the one
// thread that moves the counter. That thread signals only when a number somebody waits for is reached: up to 2026-12-25 every
// command buffer woke every waiter twice, so a present thread waiting for the last one of a frame ran for each of the frame's.
// (Upstream 0.5.90.)
//
// Both functions run with the condition variable's mutex held. `wanted` is the lowest number waited for, ~0 = none.
namespace machlator::gfx::metal::seq_wait {

constexpr uint64_t kNobody = ~0ull;

// The condition of a wait: it runs before each time the thread sleeps, so its number is on record whenever it does.
inline bool there(const std::atomic<uint64_t>& at, uint64_t& wanted, uint64_t seq) {
    if (at.load(std::memory_order_acquire) >= seq) return true;
    wanted = std::min(wanted, seq);
    return false;
}

// The counter reaches `seq`. True: somebody waits for this one, wake all; who waits for a later one puts itself on record again.
inline bool reached(std::atomic<uint64_t>& at, uint64_t& wanted, uint64_t seq) {
    at.store(seq, std::memory_order_release);
    if (seq < wanted) return false;
    wanted = kNobody;
    return true;
}

}  // namespace machlator::gfx::metal::seq_wait
