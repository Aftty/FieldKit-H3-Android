#pragma once

#include <atomic>
#include <cstdint>
#include "../../darwin/memory_pressure.hpp"

namespace machlator::gfx::vk {

// Applied only to idle resources, never to the size of an allocation requested by the game.
// A trim by itself frees the reserves once, then the next wake-up can buy the same blocks
// again. Keep a small reuse window until the watcher's hysteresis says RAM has recovered.
struct IdleBudget {
    uint64_t staging;     // unused upload buffers (still live Vulkan objects)
    uint64_t dedicated;   // unbound memory of recently destroyed large buffers
    bool prefetch;        // low-water mark for completely new allocator blocks
    constexpr bool can_recycle(uint64_t used, uint64_t bytes) const {
        return used <= staging && bytes <= staging - used;
    }
};

constexpr IdleBudget idle_budget(darwin::MemoryPressure level) {
    constexpr uint64_t mib = 1ULL << 20;
    switch (level) {
        case darwin::MemoryPressure::kWarn: return {32 * mib, 48 * mib, false};
        case darwin::MemoryPressure::kCritical: return {8 * mib, 16 * mib, false};
        default: return {64 * mib, 256 * mib, true};
    }
}

// The HITMAN watcher publishes only level changes. Other profiles keep normal behavior.
inline std::atomic<darwin::MemoryPressure> idle_pressure{darwin::MemoryPressure::kNormal};
inline IdleBudget current_idle_budget() {
    return idle_budget(idle_pressure.load(std::memory_order_relaxed));
}

}  // namespace machlator::gfx::vk
