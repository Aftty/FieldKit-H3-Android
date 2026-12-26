// Run the real reserve thread with countable fake Vulkan allocations. Linux host,
// -std=c++20 -pthread -Iruntime, Vulkan + XCB headers, link gpu_allocator.cpp only.
#include "graphics/vulkan/gpu_allocator.hpp"
#include "graphics/vulkan/idle_budget.hpp"
#include "core/logger.hpp"
#include <cassert>
#include <chrono>
#include <cstdio>

#define MLR_TEST_PFN(name) PFN_##name name = nullptr;
MLR_VK_FUNCTIONS(MLR_TEST_PFN)
#undef MLR_TEST_PFN

namespace machlator {
void log_msg(LogLevel, const char*, const char*, ...) {}
namespace gfx::vk {
static std::atomic<unsigned> made{}, freed{};
VkContext::VkContext() = default;
VkContext::~VkContext() = default;
void VkContext::mark_background_alloc_thread() {}
void VkContext::free_device_memory(VkDeviceMemory, VkDeviceSize, uint8_t) {}
bool VkContext::allocate_pool_block(VkDeviceSize, uint32_t, VkDeviceMemory& mem) {
    mem = reinterpret_cast<VkDeviceMemory>(static_cast<uintptr_t>(++made));
    return true;
}
void VkContext::free_pool_block(VkDeviceMemory, VkDeviceSize, bool) { ++freed; }
}  // namespace gfx::vk
}  // namespace machlator

// A page-aligned image can use the entire tail of a block. Replacing a texture
// in a full pool must also work when its size is between TLSF class boundaries.
static void image_ranges(machlator::gfx::vk::VkContext& ctx) {
    using namespace machlator::gfx::vk;
    using P = machlator::darwin::MemoryPressure;
    using namespace std::chrono_literals;
    constexpr VkDeviceSize mib = 1ULL << 20, page = 4096;
    GpuAllocator a(ctx);
    idle_pressure.store(P::kCritical);  // no spare blocks
    a.start();
    auto image = [&](VkDeviceSize size, VkDeviceSize alignment = 4096) {
        GpuAllocator::Allocation v{};
        const bool ok = a.allocate(GpuAllocator::kOptimal, 0, false, {size, alignment, 1}, v);
        assert(ok && v.offset % alignment == 0 && v.size == size);
        return v;
    };
    GpuAllocator::Allocation textures[12]{};
    for (auto& t : textures) t = image(8 * mib);
    const auto s = a.take_window();
    std::printf("12 page-aligned 8 MiB images: %llu MiB in blocks\n", static_cast<unsigned long long>(s.block_bytes / mib));
    assert(s.live == 12 && s.block_bytes == 96 * mib && s.free_bytes == 0);
    for (unsigned i = 0; i < 12; ++i) {
        assert(textures[i].memory == textures[i / 4 * 4].memory);
        assert(textures[i].offset == (i % 4) * 8 * mib);
    }

    const auto old = textures[1];
    a.release(old.handle);
    const auto first = image(5 * mib + page);
    const auto second = image(3 * mib - page);
    assert(first.memory == old.memory && first.offset == old.offset);
    assert(second.memory == old.memory && second.offset == old.offset + first.size);
    a.release(first.handle);
    const auto replacement = image(first.size);
    assert(replacement.memory == first.memory && replacement.offset == first.offset);
    a.release(replacement.handle);
    a.release(second.handle);

    // An almost-fitting hole needs 4096 - 256 bytes of padding, which do
    // not fit. It ends at a live neighbour and must not overlap it.
    const auto prefix = image(256, 256);
    const auto extra = image(8 * mib - 256);
    assert(extra.memory != old.memory && a.take_window().blocks == 4);
    a.release(extra.handle);
    // No explicit trim: a block that empties AFTER the low-RAM notification
    // should not hang around for the normal 4 seconds.
    for (int i = 0; i < 250 && a.take_window().blocks != 3; ++i) std::this_thread::sleep_for(10ms);
    assert(a.take_window().blocks == 3 && a.take_window().live == 12);
    a.release(prefix.handle);
    textures[1] = image(8 * mib);
    assert(textures[1].memory == old.memory && textures[1].offset == old.offset);
    for (const auto& t : textures) a.release(t.handle);
    assert(a.take_window().live == 0);
    a.shutdown();
    idle_pressure.store(P::kNormal);
    assert(made == freed);
    std::puts("GPU aligned image reuse, padding and background reclamation passed");
}

// A burst of small images immediately after an Android low-memory signal.
// One 512 KiB tail should not request a new 32 MiB block under pressure.
static void pressure_blocks(machlator::gfx::vk::VkContext& ctx) {
    using namespace machlator::gfx::vk;
    using P = machlator::darwin::MemoryPressure;
    constexpr VkDeviceSize mib = 1ULL << 20;
    GpuAllocator allocator(ctx);
    idle_pressure.store(P::kCritical);
    allocator.start();
    GpuAllocator::Allocation images[18]{};
    const auto add = [&](int i, VkDeviceSize size) {
        const bool ok = allocator.allocate(GpuAllocator::kOptimal, 0, false, {size, 4096, 1}, images[i]);
        assert(ok && images[i].size == size && images[i].offset % 4096 == 0);
    };
    for (int i = 0; i < 16; ++i) add(i, mib / 2);
    assert(allocator.take_window().block_bytes == 8 * mib);
    idle_pressure.store(P::kWarn);
    add(16, mib / 2);
    assert(allocator.take_window().block_bytes == 24 * mib);
    // Reuse a hole in the small block before growing again.
    allocator.release(images[4].handle);
    add(17, mib / 2);
    assert(images[17].memory == images[4].memory && images[17].offset == images[4].offset);
    for (int i = 0; i < 18; ++i) if (i != 4) allocator.release(images[i].handle);
    allocator.shutdown();
    idle_pressure.store(P::kNormal);
    assert(made == freed);
    std::puts("Critical 8 MiB / warning 16 MiB image blocks, reuse and shutdown passed");
}

// Two neighbouring TLSF classes contain holes below the worst-case padded size.
// The exact-size hole needs padding, but the slightly larger one is page aligned.
static void aligned_holes(machlator::gfx::vk::VkContext& ctx) {
    using namespace machlator::gfx::vk;
    using P = machlator::darwin::MemoryPressure;
    constexpr VkDeviceSize chunk = 2ULL << 20, page = 4096, hole = 4 * page, request = hole - 512;
    GpuAllocator allocator(ctx);
    idle_pressure.store(P::kCritical);
    allocator.start();
    auto image = [&](VkDeviceSize size, VkDeviceSize align = 256) {
        GpuAllocator::Allocation v{};
        const bool ok = allocator.allocate(GpuAllocator::kOptimal, 0, false, {size, align, 1}, v);
        assert(ok && v.size == size && v.offset % align == 0);
        return v;
    };
    const auto large = image(hole);
    const auto separator = image(256);
    const auto small = image(request);
    const auto guard = image(chunk - hole - 256 - request);
    GpuAllocator::Allocation rest[3]{};
    for (auto& t : rest) t = image(chunk);
    assert(allocator.take_window().free_bytes == 0 && small.offset == hole + 256);
    allocator.release(small.handle);
    allocator.release(large.handle);
    const auto replacement = image(request, page);
    assert(replacement.memory == large.memory && replacement.offset == large.offset);
    const auto tail = image(512);
    assert(tail.memory == large.memory && tail.offset == replacement.offset + request);
    const auto stats = allocator.take_window();
    assert(stats.block_bytes == 4 * chunk && stats.free_bytes == request && stats.largest_free == request);
    allocator.release(replacement.handle);
    allocator.release(tail.handle);
    allocator.release(separator.handle);
    allocator.release(guard.handle);
    for (const auto& t : rest) allocator.release(t.handle);
    allocator.shutdown();
    idle_pressure.store(P::kNormal);
    assert(made == freed);
    std::puts("Reused a page-aligned hole in the next size class without growing the pool");
}

int main() {
    using namespace machlator::gfx::vk;
    using P = machlator::darwin::MemoryPressure;
    using namespace std::chrono_literals;
    vkCreateBuffer = [](VkDevice, const VkBufferCreateInfo* info, const VkAllocationCallbacks*, VkBuffer* b) {
        *b = reinterpret_cast<VkBuffer>(static_cast<uintptr_t>(info->size));
        return VK_SUCCESS;
    };
    vkGetBufferMemoryRequirements = [](VkDevice, VkBuffer b, VkMemoryRequirements* r) {
        *r = {reinterpret_cast<uintptr_t>(b), 256, 1};
    };
    vkBindBufferMemory = [](VkDevice, VkBuffer, VkDeviceMemory, VkDeviceSize) { return VK_SUCCESS; };
    vkDestroyBuffer = [](VkDevice, VkBuffer, const VkAllocationCallbacks*) {};
    VkContext ctx;
    GpuAllocator allocator(ctx);
    allocator.start();
    auto wait_for = [&](uint64_t count) {
        for (int i = 0; i < 300; ++i) {
            if (allocator.take_window().blocks == count) return;
            std::this_thread::sleep_for(10ms);
        }
        assert(false && "reserve thread did not reach expected block count");
    };
    GpuAllocator::Allocation images[5]{};
    for (unsigned i = 0; i < 4; ++i) {
        const bool ok = allocator.allocate(GpuAllocator::kOptimal, 0, false, {8ULL << 20, 256, 1}, images[i]);
        assert(ok);
    }
    wait_for(2);  // one completely full 32 MiB block, one idle reserve
    idle_pressure.store(P::kCritical);
    allocator.trim();
    wait_for(1);
    std::this_thread::sleep_for(1100ms);  // more than two normal refill ticks
    assert(made == 2 && freed == 1 && allocator.take_window().live == 4);
    // A genuine request still succeeds. Releasing its block must not evict any live ranges.
    const bool ok = allocator.allocate(GpuAllocator::kOptimal, 0, false, {8ULL << 20, 256, 1}, images[4]);
    assert(ok && made == 3);
    allocator.release(images[4].handle);
    allocator.trim();
    wait_for(1);
    idle_pressure.store(P::kNormal);
    wait_for(2);
    for (unsigned i = 0; i < 4; ++i) allocator.release(images[i].handle);
    allocator.shutdown();
    assert(made == 4 && made == freed);
    std::puts("GPU reserve pressure, demand allocation, recovery and shutdown passed");
    image_ranges(ctx);
    pressure_blocks(ctx);
    aligned_holes(ctx);
}
