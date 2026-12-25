#pragma once

#include <vulkan/vulkan_core.h>

namespace machlator::gfx::vk {

// The Metal view check and VkImageFormatListCreateInfo must agree on both
// directions of every pair. Compressed views must also keep the block extent.
struct ViewFormatPair {
    VkFormat linear;
    VkFormat srgb;
};
inline constexpr ViewFormatPair kViewFormatPairs[] = {
    {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB},
    {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB},
    {VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_FORMAT_BC1_RGBA_SRGB_BLOCK},
    {VK_FORMAT_BC2_UNORM_BLOCK, VK_FORMAT_BC2_SRGB_BLOCK},
    {VK_FORMAT_BC3_UNORM_BLOCK, VK_FORMAT_BC3_SRGB_BLOCK},
    {VK_FORMAT_BC7_UNORM_BLOCK, VK_FORMAT_BC7_SRGB_BLOCK},
    {VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK, VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK},
    {VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK, VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK},
    {VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK, VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK},
#define MLR_ASTC(s, l, w, h) {VK_FORMAT_ASTC_##w##x##h##_UNORM_BLOCK, VK_FORMAT_ASTC_##w##x##h##_SRGB_BLOCK},
#include "astc_formats.inc"
#undef MLR_ASTC
};

// R8/RG8 sRGB support is optional. Keep ordinary R8/RG8 UNORM images single
// format, but allow sRGB images to be viewed without the sRGB decode.
constexpr VkFormat srgb_to_unorm(VkFormat f) {
    if (f == VK_FORMAT_R8_SRGB) return VK_FORMAT_R8_UNORM;
    if (f == VK_FORMAT_R8G8_SRGB) return VK_FORMAT_R8G8_UNORM;
    for (auto pair : kViewFormatPairs) {
        if (pair.srgb == f) return pair.linear;
    }
    return f;
}

constexpr VkFormat srgb_twin(VkFormat f) {
    for (auto pair : kViewFormatPairs) {
        if (pair.linear == f) return pair.srgb;
    }
    return srgb_to_unorm(f);
}

}  // namespace machlator::gfx::vk
