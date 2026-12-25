#pragma once

// When the runtime gives unused memory back by itself. Android 14 and later no longer tell an app that is in front that
// memory runs low (onTrimMemory: only UI_HIDDEN and BACKGROUND still come), so the phone's own figure is watched:
// MemAvailable against the runtime's own idle-reserve thresholds. What is given back is what nobody uses: empty blocks of
// the GPU allocator, memory released and not yet freed, malloc's free pages. Nothing of the game's is touched.
//
// No dependencies but that header: tests/test_hitman/native_logic_test.cpp.

#include <cstdint>

#include "../darwin/memory_pressure.hpp"

namespace machlator::game {

class MemoryRelief {
public:
    struct Action {
        bool say = false;    // the level changed: worth a line
        int trim_level = 0;  // onTrimMemory's number for gfx::metal::on_memory_trim, 0 = nothing to do
    };
    // The allocator can give back idle memory before the game itself needs a
    // pressure warning. Keep the guest dispatch thresholds unchanged. The two
    // exit thresholds prevent a successful trim immediately refilling the pools.
    static constexpr darwin::MemoryPressure reserve_level(uint64_t available, uint64_t total,
                                                          darwin::MemoryPressure level) {
        using P = darwin::MemoryPressure;
        if (!total || available > total) return level;
        const uint64_t permille = available * 1000 / total;
        if (permille < 90 || (level == P::kCritical && permille < 115)) return P::kCritical;
        if (permille < 150 || (level != P::kNormal && permille < 180)) return P::kWarn;
        return P::kNormal;
    }
    // About once a second. Retry while pressure persists to collect newly idle resources.
    constexpr Action step(uint64_t available, uint64_t total, int64_t now_ns) {
        using darwin::MemoryPressure;
        const MemoryPressure next = reserve_level(available, total, level_);
        Action a;
        a.say = next != level_;
        const bool worse = next > level_;
        level_ = next;
        if (next == MemoryPressure::kNormal) return a;
        const auto interval = next == MemoryPressure::kCritical ? kCriticalAgainNs : kAgainNs;
        if (worse || now_ns - last_ns_ >= interval) {
            a.trim_level = next == MemoryPressure::kCritical ? kRunningCritical : kRunningLow;
            last_ns_ = now_ns;
        }
        return a;
    }
    constexpr darwin::MemoryPressure level() const { return level_; }

    static constexpr int kRunningLow = 10, kRunningCritical = 15;  // ComponentCallbacks2.TRIM_MEMORY_RUNNING_*
    static constexpr int64_t kCriticalAgainNs = 10'000'000'000;
    static constexpr int64_t kAgainNs = 30'000'000'000;

private:
    darwin::MemoryPressure level_ = darwin::MemoryPressure::kNormal;
    int64_t last_ns_ = 0;
};

constexpr const char* pressure_name(darwin::MemoryPressure p) {
    return p == darwin::MemoryPressure::kCritical ? "critical" : p == darwin::MemoryPressure::kWarn ? "warn" : "normal";
}

}  // namespace machlator::game
