// Optional Vulkan integration test. From the repo root, with Vulkan headers installed:
// g++ -std=c++20 -Iruntime tests/test_metal_logic/upload_pitch_vulkan_test.cpp -l:libvulkan.so.1 -o upload-vk
// VK_ICD_FILENAMES=/usr/lib/chromium/vk_swiftshader_icd.json ./upload-vk
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <vulkan/vulkan.h>

#include "graphics/metal/texture_block.hpp"
using machlator::gfx::metal::TextureBlock;
#include "graphics/metal/metal_runtime_upload_pitch.inl"
#include "graphics/metal/texture_budget.hpp"

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); std::exit(1); } } while (0)
#define VK_OK(call) CHECK((call) == VK_SUCCESS)

int main() {
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    VkInstance instance;
    VK_OK(vkCreateInstance(&ici, nullptr, &instance));
    uint32_t count = 0;
    VK_OK(vkEnumeratePhysicalDevices(instance, &count, nullptr));
    CHECK(count);
    std::vector<VkPhysicalDevice> devices(count);
    VK_OK(vkEnumeratePhysicalDevices(instance, &count, devices.data()));
    VkPhysicalDevice gpu = devices.front();
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(gpu, &props);
    std::printf("Vulkan upload test on %s\n", props.deviceName);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families.data());
    uint32_t family = 0;
    while (family < count && !(families[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) ++family;
    CHECK(family < count);
    const float priority = 1.0f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &priority;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    VkPhysicalDeviceFeatures available{}, enabled{};
    vkGetPhysicalDeviceFeatures(gpu, &available);
    enabled.textureCompressionASTC_LDR = available.textureCompressionASTC_LDR;
    enabled.textureCompressionBC = available.textureCompressionBC;
    dci.pEnabledFeatures = &enabled;
    VkDevice device;
    VK_OK(vkCreateDevice(gpu, &dci, nullptr, &device));
    VkQueue queue;
    vkGetDeviceQueue(device, family, 0, &queue);
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.queueFamilyIndex = family;
    VkCommandPool pool;
    VK_OK(vkCreateCommandPool(device, &pci, nullptr, &pool));
    VkCommandBufferAllocateInfo aci{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    aci.commandPool = pool;
    aci.commandBufferCount = 1;
    aci.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    VkCommandBuffer cmd;
    VK_OK(vkAllocateCommandBuffers(device, &aci, &cmd));
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(gpu, &memory);
    auto allocate = [&](VkMemoryRequirements req, VkMemoryPropertyFlags flags) {
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
            if (!(req.memoryTypeBits & (1u << i)) || (memory.memoryTypes[i].propertyFlags & flags) != flags) continue;
            ai.memoryTypeIndex = i;
            VkDeviceMemory mem;
            VK_OK(vkAllocateMemory(device, &ai, nullptr, &mem));
            return mem;
        }
        std::fprintf(stderr, "No compatible memory type\n");
        std::exit(1);
    };

    constexpr VkDeviceSize offset = 32, readback = 4096;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.size = 4 * readback;
    bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VkBuffer buffer;
    VK_OK(vkCreateBuffer(device, &bci, nullptr, &buffer));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, buffer, &req);
    auto host = allocate(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK_OK(vkBindBufferMemory(device, buffer, host, 0));
    void* mapped;
    VK_OK(vkMapMemory(device, host, 0, bci.size, 0, &mapped));
    auto* data = static_cast<uint8_t*>(mapped);

    auto test = [&](bool stage, uint32_t width, uint32_t height, uint32_t depth, uint32_t row, uint32_t slice,
                    uint32_t copies, bool bc = false, bool snapshot = false, VkFormat astc = VK_FORMAT_UNDEFINED,
                    TextureBlock footprint = 1) {
        const TextureBlock block = bc ? TextureBlock(4) : footprint;
        const uint32_t bytes = block.compressed() ? 16 : 4;
        const uint32_t row_bytes = (width + block.width - 1) / block.width * bytes;
        const uint32_t rows = (height + block.height - 1) / block.height;
        const uint32_t span = (depth - 1) * slice + (rows - 1) * row + row_bytes;
        // Valid ASTC LDR void-extent blocks. Alternate red and green by
        // block position to catch transposed footprints and padding reads.
        auto channel = [](uint32_t x, uint32_t y, uint32_t c) -> uint8_t {
            return (c == 0 ? x & 1 : c == 1 ? y & 1 : c == 2 ? (x ^ y) & 1 : 1) ? 255 : 0;
        };
        std::vector<uint8_t> input(span, 0xa5), expected;
        for (uint32_t z = 0; z < depth; ++z) {
            for (uint32_t y = 0; y < rows; ++y) {
                for (uint32_t x = 0; x < row_bytes; ++x) {
                    uint8_t value = 91 * z + 73 * y + x;
                    if (astc != VK_FORMAT_UNDEFINED) {
                        const uint32_t byte = x % 16;
                        value = byte == 0 ? 0xfc : byte == 1 ? 0xfd : byte < 8 ? 0xff : channel(x / 16, y, (byte - 8) / 2);
                    }
                    input[z * slice + y * row + x] = value;
                    expected.push_back(value);
                }
            }
        }
        UploadPitch pitch;
        CHECK(pitch.plan(width, height, depth, block, bytes, row, slice));
        CHECK(pitch.span == span && pitch.packed == expected.size() && offset + span <= readback);
        std::memset(data, 0xcd, bci.size);
        VkBufferImageCopy r{};
        r.bufferOffset = offset;
        r.imageExtent = {width, height, depth};
        r.imageOffset.z = depth > 1 ? 2 : 0;
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        UploadPitch upload = pitch;
        if (snapshot) {
            // An upload copied to a private snapshot loses both the original offset and all row/slice padding.
            CHECK(pitch.describe(r, offset + span, block, bytes, bytes));
            std::vector<uint8_t> original(offset + span, 0xdd);
            std::memcpy(original.data() + offset, input.data(), span);
            pitch.stage(data, original.data() + r.bufferOffset);
            CHECK(data[pitch.packed] == 0xcd);
            r.bufferOffset = 0;
            CHECK(upload.plan(width, height, depth, block, bytes, 0, 0));
            CHECK(upload.describe(r, pitch.packed, block, bytes, bytes));
        } else if (stage) pitch.stage(data + offset, input.data());
        else {
            std::memcpy(data + offset, input.data(), span);
            CHECK(pitch.describe(r, offset + span, block, bytes, bytes));
        }

        VkImageCreateInfo image_info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        image_info.imageType = depth > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
        image_info.format = astc != VK_FORMAT_UNDEFINED ? astc : bc ? VK_FORMAT_BC7_UNORM_BLOCK : VK_FORMAT_R8G8B8A8_UNORM;
        image_info.extent = {width, height, depth + uint32_t(r.imageOffset.z)};
        image_info.mipLevels = image_info.arrayLayers = 1;
        image_info.samples = VK_SAMPLE_COUNT_1_BIT;
        image_info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VkImage image;
        VK_OK(vkCreateImage(device, &image_info, nullptr, &image));
        vkGetImageMemoryRequirements(device, image, &req);
        auto backing = allocate(req, 0);
        VK_OK(vkBindImageMemory(device, image, backing, 0));
        VK_OK(vkResetCommandPool(device, pool, 0));
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        VK_OK(vkBeginCommandBuffer(cmd, &begin));
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = image;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                             0, nullptr, 0, nullptr, 1, &barrier);
        uint32_t recorded = 0;
        auto emit = [&](const VkBufferImageCopy& region) {
            vkCmdCopyBufferToImage(cmd, buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            ++recorded;
        };
        if (stage) emit(r);
        else upload.record(r, emit);
        CHECK(recorded == copies);
        barrier.oldLayout = barrier.newLayout;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                             0, nullptr, 0, nullptr, 1, &barrier);
        r.bufferOffset = readback;
        r.bufferRowLength = r.bufferImageHeight = 0;
        vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &r);
        // Also read back to Metal byte strides and verify every gap remains untouched.
        // Non-integral CPU strides in the first test can only be staged, not described to Vulkan.
        const bool direct = row % bytes == 0;
        if (direct) {
            r.bufferOffset = 2 * readback;
            CHECK(pitch.describe(r, bci.size, block, bytes, bytes));
            pitch.record(r, [&](const VkBufferImageCopy& region) {
                vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
            });
        }
        VkImage decoded{};
        VkDeviceMemory decoded_memory{};
        if (astc != VK_FORMAT_UNDEFINED) {
            VkFormatProperties sf{}, df{};
            vkGetPhysicalDeviceFormatProperties(gpu, astc, &sf);
            vkGetPhysicalDeviceFormatProperties(gpu, VK_FORMAT_R8G8B8A8_UNORM, &df);
            if ((sf.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) &&
                (df.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT)) {
                CHECK(width * height * 4 <= readback && depth == 1);
                image_info.format = VK_FORMAT_R8G8B8A8_UNORM;
                VK_OK(vkCreateImage(device, &image_info, nullptr, &decoded));
                vkGetImageMemoryRequirements(device, decoded, &req);
                decoded_memory = allocate(req, 0);
                VK_OK(vkBindImageMemory(device, decoded, decoded_memory, 0));
                barrier.image = decoded;
                barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                barrier.srcAccessMask = 0;
                barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                     0, nullptr, 0, nullptr, 1, &barrier);
                VkImageBlit blit{};
                blit.srcSubresource = blit.dstSubresource = r.imageSubresource;
                blit.srcOffsets[1] = blit.dstOffsets[1] = {int32_t(width), int32_t(height), 1};
                vkCmdBlitImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, decoded, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               1, &blit, VK_FILTER_NEAREST);
                barrier.oldLayout = barrier.newLayout;
                barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
                barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                                     0, nullptr, 0, nullptr, 1, &barrier);
                r.bufferOffset = 3 * readback;
                r.bufferRowLength = r.bufferImageHeight = 0;
                vkCmdCopyImageToBuffer(cmd, decoded, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &r);
            }
        }
        VkMemoryBarrier host_barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        host_barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        host_barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0,
                             1, &host_barrier, 0, nullptr, 0, nullptr);
        VK_OK(vkEndCommandBuffer(cmd));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        VK_OK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
        VK_OK(vkQueueWaitIdle(queue));
        CHECK(std::memcmp(expected.data(), data + readback, expected.size()) == 0);
        CHECK(data[readback + expected.size()] == 0xcd);
        if (direct) {
            std::vector<uint8_t> padded(span + 1, 0xcd);
            for (uint32_t z = 0; z < depth; ++z) {
                for (uint32_t y = 0; y < rows; ++y) {
                    std::memcpy(padded.data() + z * slice + y * row, expected.data() + (z * rows + y) * row_bytes, row_bytes);
                }
            }
            CHECK(std::memcmp(padded.data(), data + 2 * readback, padded.size()) == 0);
        }
        if (decoded) {
            for (uint32_t y = 0; y < height; ++y)
                for (uint32_t x = 0; x < width; ++x)
                    for (uint32_t c = 0; c < 4; ++c)
                        CHECK(data[3 * readback + 4 * (y * width + x) + c] == channel(x / block.width, y / block.height, c));
            std::printf("Pixels OK format=%d %ux%u\n", int(astc), width, height);
            vkDestroyImage(device, decoded, nullptr);
            vkFreeMemory(device, decoded_memory, nullptr);
        }
        std::printf("OK %s %s %ux%ux%u row=%u slice=%u copies=%u\n", snapshot ? "snapshot" : stage ? "stage" : "blit",
                    astc != VK_FORMAT_UNDEFINED ? "ASTC" : bc ? "BC7" : "RGBA8", width, height, depth, row, slice, recorded);
        vkDestroyImage(device, image, nullptr);
        vkFreeMemory(device, backing, nullptr);
    };

    test(true, 3, 2, 2, 13, 32, 1);
    test(true, 20, 2, 3, 96, 256, 1);
    test(false, 20, 2, 3, 96, 256, 3);
    test(false, 20, 2, 3, 96, 288, 1);
    test(false, 20, 2, 3, 96, 256, 1, false, true);
    VkImageFormatProperties bc_props{};
    if (vkGetPhysicalDeviceImageFormatProperties(gpu, VK_FORMAT_BC7_UNORM_BLOCK, VK_IMAGE_TYPE_2D,
            VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            0, &bc_props) == VK_SUCCESS) {
        // Compare the image storage the driver actually requests, separately from logical
        // omitted bytes. This does not measure resident memory or allocator block overhead.
        if (bc_props.maxExtent.width >= 4096 && bc_props.maxExtent.height >= 2048 && bc_props.maxMipLevels >= 13) {
            auto requirements = [&](uint32_t side) {
                const uint32_t skip = machlator::gfx::metal::trimmed_levels(4096, 2048, 13, side);
                VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
                ci.imageType = VK_IMAGE_TYPE_2D;
                ci.format = VK_FORMAT_BC7_UNORM_BLOCK;
                ci.extent = {4096U >> skip, 2048U >> skip, 1};
                ci.mipLevels = 13 - skip;
                ci.arrayLayers = 1;
                ci.samples = VK_SAMPLE_COUNT_1_BIT;
                ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
                VkImage image{};
                VK_OK(vkCreateImage(device, &ci, nullptr, &image));
                VkMemoryRequirements req{};
                vkGetImageMemoryRequirements(device, image, &req);
                vkDestroyImage(device, image, nullptr);
                std::printf("BC7 4096x2048 side=%u levels=%u required_bytes=%llu\n",
                            side, ci.mipLevels, static_cast<unsigned long long>(req.size));
                return req.size;
            };
            const auto original = requirements(0);
            const auto medium = requirements(1024);
            const auto small = requirements(512);
            CHECK(small && small < medium && medium < original);
        }
        test(true, 7, 5, 1, 256, 0, 1, true);
        test(false, 7, 5, 1, 256, 0, 1, true);
        test(false, 7, 5, 1, 256, 0, 1, true, true);
    } else std::puts("SKIP BC7 transfers unsupported on this driver");
    if (enabled.textureCompressionASTC_LDR) {
        constexpr TextureBlock footprints[] = {{4,4}, {5,4}, {5,5}, {6,5}, {6,6}, {8,5}, {8,6}, {8,8},
                                               {10,5}, {10,6}, {10,8}, {10,10}, {12,10}, {12,12}};
        for (int i = 0; i < 28; ++i) {
            const auto f = static_cast<VkFormat>(VK_FORMAT_ASTC_4x4_UNORM_BLOCK + i);
            const auto block = footprints[i / 2];
            test(false, 23, 19, 1, 128, 0, 1, false, false, f, block);
            test(false, 23, 19, 1, 128, 0, 1, false, true, f, block);
            test(true, 3, 2, 1, 16, 0, 1, false, false, f, block);
        }
    } else std::puts("SKIP ASTC transfers unsupported on this driver");
    vkUnmapMemory(device, host);
    vkDestroyBuffer(device, buffer, nullptr);
    vkFreeMemory(device, host, nullptr);
    vkDestroyCommandPool(device, pool, nullptr);
    vkDestroyDevice(device, nullptr);
    vkDestroyInstance(instance, nullptr);
}
