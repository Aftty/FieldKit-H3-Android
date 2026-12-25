// Device-free. Use a Vulkan SDK include directory or the NDK's Vulkan headers.
// g++ -std=c++20 -Iruntime -I"$VULKAN_INCLUDE" -fsyntax-only tests/test_metal_logic/view_formats_test.cpp
#include "graphics/vulkan/view_formats.hpp"

using machlator::gfx::vk::srgb_to_unorm;
using machlator::gfx::vk::srgb_twin;

constexpr bool views_match(VkFormat linear, VkFormat srgb) {
    return srgb_twin(linear) == srgb && srgb_twin(srgb) == linear &&
           srgb_to_unorm(srgb) == linear && srgb_to_unorm(linear) == linear;
}

static_assert(views_match(VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB));
static_assert(views_match(VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB));
static_assert(views_match(VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_FORMAT_BC1_RGBA_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_BC2_UNORM_BLOCK, VK_FORMAT_BC2_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_BC3_UNORM_BLOCK, VK_FORMAT_BC3_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_BC7_UNORM_BLOCK, VK_FORMAT_BC7_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK, VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK, VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK, VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_ASTC_4x4_UNORM_BLOCK, VK_FORMAT_ASTC_4x4_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_ASTC_5x5_UNORM_BLOCK, VK_FORMAT_ASTC_5x5_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_ASTC_6x6_UNORM_BLOCK, VK_FORMAT_ASTC_6x6_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_ASTC_8x8_UNORM_BLOCK, VK_FORMAT_ASTC_8x8_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_ASTC_10x10_UNORM_BLOCK, VK_FORMAT_ASTC_10x10_SRGB_BLOCK));
static_assert(views_match(VK_FORMAT_ASTC_12x12_UNORM_BLOCK, VK_FORMAT_ASTC_12x12_SRGB_BLOCK));

constexpr bool all_astc_views_match() {
    for (int i = 0; i < 14; ++i) {
        if (!views_match(static_cast<VkFormat>(VK_FORMAT_ASTC_4x4_UNORM_BLOCK + 2 * i),
                         static_cast<VkFormat>(VK_FORMAT_ASTC_4x4_SRGB_BLOCK + 2 * i))) return false;
    }
    return true;
}
static_assert(all_astc_views_match());

// Keep optional formats one-way and never reinterpret data textures as sRGB.
static_assert(srgb_twin(VK_FORMAT_R8_SRGB) == VK_FORMAT_R8_UNORM);
static_assert(srgb_twin(VK_FORMAT_R8_UNORM) == VK_FORMAT_R8_UNORM);
static_assert(srgb_twin(VK_FORMAT_R8G8_SRGB) == VK_FORMAT_R8G8_UNORM);
static_assert(srgb_twin(VK_FORMAT_R8G8_UNORM) == VK_FORMAT_R8G8_UNORM);
static_assert(srgb_twin(VK_FORMAT_BC5_SNORM_BLOCK) == VK_FORMAT_BC5_SNORM_BLOCK);
static_assert(srgb_twin(VK_FORMAT_D32_SFLOAT) == VK_FORMAT_D32_SFLOAT);
static_assert(srgb_to_unorm(VK_FORMAT_BC5_UNORM_BLOCK) != srgb_to_unorm(VK_FORMAT_BC5_SNORM_BLOCK));
