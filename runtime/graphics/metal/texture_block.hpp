#pragma once

#include <cstdint>

namespace machlator::gfx::metal {

// Vulkan measures pitches in texels, Metal in bytes. ASTC blocks are 16 bytes
// for every footprint, including those with different horizontal and vertical steps.
struct TextureBlock {
    uint32_t width, height;
    constexpr TextureBlock(uint32_t side = 1) : width(side), height(side) {}
    constexpr TextureBlock(uint32_t w, uint32_t h) : width(w), height(h) {}
    constexpr bool operator==(TextureBlock b) const { return width == b.width && height == b.height; }
    constexpr bool valid() const { return width && height; }
    constexpr bool compressed() const { return width > 1 || height > 1; }
    constexpr uint64_t columns(uint64_t w) const { return w / width + (w % width != 0); }
    constexpr uint64_t rows(uint64_t h) const { return h / height + (h % height != 0); }
};

}  // namespace machlator::gfx::metal
