#pragma once

#include <algorithm>
#include <atomic>
#include <array>
#include <cstdint>

#include "texture_block.hpp"

namespace machlator::gfx::metal {

// Only after the caller has checked the format, usage, sample count and backing.
// Keep a complete usable mip and require exact level coordinates for the copy path.
constexpr uint32_t trimmed_levels(uint64_t w, uint64_t h, uint64_t levels, uint32_t side) {
    if (!side || !w || !h || levels < 2) return 0;
    uint32_t skip = 0;
    while (std::max(w, h) > side) {
        if (++skip >= levels || ((w | h) & 1)) return 0;
        w >>= 1;
        h >>= 1;
    }
    return skip;
}

// Logical payload only. Vulkan alignment, image layouts and pooled block reuse
// make it impossible to infer physical RAM saved from the skipped levels.
constexpr uint64_t omitted_texels_bytes(uint64_t w, uint64_t h, uint32_t layers, uint32_t skip,
                                       uint32_t block_bytes, TextureBlock block_dim) {
    uint64_t bytes = 0;
    for (uint32_t m = 0; m < skip; ++m) {
        bytes += block_dim.columns(w) * block_dim.rows(h) * block_bytes * layers;
        w >>= 1;
        h >>= 1;
    }
    return bytes;
}

// Classify at creation. Changing the limit mid-stream can leave one end
// of a blit without a level that the other end still expects.
enum class TextureClass : uint8_t { plain, kind, usage, levels, shape, fits, limited, count };
struct TexturePlan {
    TextureClass category;
    uint32_t skip = 0;
    bool implicit = false;
};

constexpr TexturePlan plan_texture(uint64_t w, uint64_t h, uint64_t levels, uint64_t type, uint64_t samples,
                                  uint64_t usage, bool buffer, bool compressed, uint32_t side, bool implicit_reads) {
    if (!compressed) return {TextureClass::plain};
    if ((type != 2 && type != 3) || samples > 1 || buffer) return {TextureClass::kind};
    // Metal usage 0 (Unknown) and 16 (PixelFormatView only) select the same
    // sampled + transfer path as ShaderRead for a block-compressed HITMAN image.
    // Never generalize this to storage, atomic, render-target or unknown flag bits.
    if ((usage & ~0x11ULL) || (!(usage & 1) && !implicit_reads)) return {TextureClass::usage};
    if (levels < 2) return {TextureClass::levels};
    if (!side || std::max(w, h) <= side) return {TextureClass::fits};
    const uint32_t skip = trimmed_levels(w, h, levels, side);
    if (!skip) return {TextureClass::shape};  // would lose all levels or exact coordinates
    return {TextureClass::limited, skip, !(usage & 1)};
}

// Each owner carries its contribution until GPU retirement. The two projections
// count additional removable payload, not Vulkan reservation or physical RAM.
struct TextureCharge {
    TextureClass category = TextureClass::plain;
    bool implicit = false;
    uint64_t to512 = 0, to256 = 0;
    bool rectangular = false;
};

constexpr TextureCharge texture_charge(TexturePlan plan, uint64_t w, uint64_t h, uint64_t levels, uint32_t layers,
                                       uint32_t block_bytes, TextureBlock block_dim) {
    TextureCharge charge{plan.category, plan.implicit};
    charge.rectangular = block_dim.width != block_dim.height;
    if (plan.category != TextureClass::limited && plan.category != TextureClass::fits) return charge;
    const auto extra = [&](uint32_t side) {
        const uint32_t n = trimmed_levels(w, h, levels, side);
        return n > plan.skip ? omitted_texels_bytes(w >> plan.skip, h >> plan.skip, layers, n - plan.skip,
                                                   block_bytes, block_dim) : uint64_t{0};
    };
    charge.to512 = extra(512);
    charge.to256 = extra(256);
    return charge;
}

struct TextureDistribution {
    std::array<std::atomic<uint64_t>, static_cast<unsigned>(TextureClass::count)> bytes{};
    std::atomic<uint64_t> implicit{0}, to512{0}, to256{0};

    // Live allocations, not views. No image handles or user-provided names.
    std::array<std::atomic<uint64_t>, 512> plain_by_format{};
    std::atomic<uint64_t> rect_bytes{0}, rect_live{0};
    std::atomic<uint32_t> first_rect{0}, first_unknown{0}, first_refused{0};

    static void note_first(std::atomic<uint32_t>& target, uint64_t fmt) {
        if (!fmt || fmt > UINT16_MAX || target.load(std::memory_order_relaxed)) return;
        uint32_t none = 0;
        target.compare_exchange_strong(none, static_cast<uint32_t>(fmt), std::memory_order_relaxed);
    }

    struct Largest { uint32_t format = 0; uint64_t bytes = 0; };
    Largest largest_plain() const {
        Largest peak{};
        for (uint32_t i = 0; i < plain_by_format.size(); ++i) {
            const auto size = plain_by_format[i].load(std::memory_order_relaxed);
            if (size > peak.bytes) peak = {i, size};
        }
        return peak;
    }

    void update(TextureCharge c, uint64_t size, bool add, uint32_t format = 0) {
        const auto adjust = [add](std::atomic<uint64_t>& value, uint64_t delta) {
            if (!delta) return;
            if (add) value.fetch_add(delta, std::memory_order_relaxed);
            else value.fetch_sub(delta, std::memory_order_relaxed);
        };
        adjust(bytes[static_cast<unsigned>(c.category)], size);
        if (c.category == TextureClass::plain && format < plain_by_format.size())
            adjust(plain_by_format[format], size);
        if (c.rectangular) {
            if (add) note_first(first_rect, format);
            adjust(rect_bytes, size);
            adjust(rect_live, 1);
        }
        adjust(implicit, c.implicit);
        adjust(to512, c.to512);
        adjust(to256, c.to256);
    }
    uint64_t get(TextureClass c) const { return bytes[static_cast<unsigned>(c)].load(std::memory_order_relaxed); }
};

// Once per accounted VkImage, never per Metal view. An image stays charged
// between the last wrapper release and completion of the GPU retirement ticket.
struct TextureBudget {
    std::atomic<uint64_t> capped{0}, omitted{0}, pending{0};

    void created(uint64_t skipped) {
        if (!skipped) return;
        capped.fetch_add(1, std::memory_order_relaxed);
        omitted.fetch_add(skipped, std::memory_order_relaxed);
    }
    void queued(uint64_t bytes) { pending.fetch_add(bytes, std::memory_order_relaxed); }
    void retired(uint64_t bytes, uint64_t skipped) {
        pending.fetch_sub(bytes, std::memory_order_relaxed);
        if (!skipped) return;
        omitted.fetch_sub(skipped, std::memory_order_relaxed);
        capped.fetch_sub(1, std::memory_order_relaxed);
    }
};

}  // namespace machlator::gfx::metal
