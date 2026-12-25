#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

namespace machlator::gfx::metal::render_policy {

// Per-game process. Only the HITMAN profile opts in, during prepare(), before the device or any workers exist.
// The launcher changes these between launches. A sampler cache never mixes two policies on one device.
enum class Filter : uint8_t { game, soft, fast };
struct Policy {
    bool complete = false;
    Filter filter = Filter::game;
    bool allow_implicit_compressed_reads = false;
    constexpr bool use_pass_history(bool asynchronous) const { return asynchronous && !complete; }
};
inline Policy current;
inline std::atomic<uint64_t> changed_samplers{0};

constexpr Policy hitman(std::string_view complete, std::string_view filter) {
    return {complete != "0", filter == "soft" ? Filter::soft : filter == "fast" ? Filter::fast : Filter::game, true};
}

// A view that refers only to levels removed by a texture cap uses the first
// retained mip as a proxy. The proxy must not add levels to Metal's count.
struct CappedView {
    uint32_t skip, omitted;
    uint64_t base, count;
};
constexpr CappedView capped_view(uint32_t skip, uint64_t first, uint64_t count) {
    if (first >= skip) return {0, 0, first - skip, count};
    const uint32_t missing = skip - static_cast<uint32_t>(first);
    if (count <= missing) return {missing, static_cast<uint32_t>(count), 0, 1};
    return {missing, 0, 0, count - missing};
}

// Restrict experiments to normalized, linearly filtered, tiled mip chains. This is a sampler heuristic,
// not a material classifier. The Dref twin always uses the original options. No shader/cache format changes.
struct Sampling {
    bool normalized, linear, tiled, comparison_or_reduction;
    float min_lod, max_lod;
    bool mip_linear;
    float bias, anisotropy;
};
constexpr bool adjust(Filter mode, Sampling& s) {
    if (mode == Filter::game || !s.normalized || !s.linear || !s.tiled || s.comparison_or_reduction ||
        !(s.max_lod >= 1.0f && s.max_lod > s.min_lod)) return false;
    if (mode == Filter::fast) {
        if (!(s.anisotropy > 2.0f)) return false;
        s.anisotropy = 2.0f;
    } else {
        // +0.5 is inside Vulkan's guaranteed bias range. Preserve a coarser bias requested by the game.
        if (s.mip_linear && s.bias >= 0.5f) return false;
        s.mip_linear = true;
        if (s.bias < 0.5f) s.bias = 0.5f;
    }
    return true;
}
}  // namespace machlator::gfx::metal::render_policy
