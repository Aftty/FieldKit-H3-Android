#include "device_report.hpp"

#include <algorithm>
#include <string>
#include <unordered_set>
#include <vector>

#include "../../core/startup_trace.hpp"
#include "vk_context.hpp"

namespace machlator::gfx::vk {
namespace {

// VK_EXT_map_memory_placed is newer than the NDK's headers (vk_context.cpp has the same).
struct MapPlacedFeatures {
    VkStructureType sType;
    void* pNext;
    VkBool32 memoryMapPlaced;
    VkBool32 memoryMapRangePlaced;
    VkBool32 memoryUnmapReserve;
};
constexpr VkStructureType kStypeMapPlacedFeatures = static_cast<VkStructureType>(1000272000);

unsigned long long mib(VkDeviceSize v) { return static_cast<unsigned long long>(v >> 20); }

}  // namespace

void trace_device_report(const VkContext& vk) {
    if (!trace::on() || vk.physical_device() == VK_NULL_HANDLE) return;
    const VkPhysicalDevice pd = vk.physical_device();
    constexpr LogLevel kInfo = LogLevel::Info;

    uint32_t n = 0;
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> props(n);
    vkEnumerateDeviceExtensionProperties(pd, nullptr, &n, props.data());
    std::unordered_set<std::string> exts;
    for (uint32_t i = 0; i < n && i < props.size(); ++i) exts.insert(props[i].extensionName);
    const auto has = [&exts](const char* name) { return exts.count(name) != 0 ? 1 : 0; };

    // --- Properties ---
    VkPhysicalDeviceVulkan13Properties p13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES};
    VkPhysicalDeviceDriverProperties drv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceMaintenance3Properties m3{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    p2.pNext = &p13;
    p13.pNext = &drv;
    drv.pNext = &m3;
    vkGetPhysicalDeviceProperties2(pd, &p2);
    const VkPhysicalDeviceProperties& p = p2.properties;
    trace::line(kInfo, "stage=vulkan check=device name=%s driver=%s driver_id=%d driver_version=0x%x api=%u.%u.%u",
                trace::token(p.deviceName, 48).c_str(), trace::token(drv.driverInfo, 60, true).c_str(),
                static_cast<int>(drv.driverID), p.driverVersion, VK_API_VERSION_MAJOR(p.apiVersion),
                VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion));
    trace::line(kInfo, "stage=vulkan check=limits max_allocation_mib=%llu sparse_space_mib=%llu subgroup_min=%u "
                "subgroup_max=%u shared_memory=%u push_constants=%u max_allocations=%u",
                mib(m3.maxMemoryAllocationSize), mib(p.limits.sparseAddressSpaceSize), p13.minSubgroupSize,
                p13.maxSubgroupSize, p.limits.maxComputeSharedMemorySize, p.limits.maxPushConstantsSize,
                p.limits.maxMemoryAllocationCount);

    // --- Features: a structure of an extension is only passed to a driver that has the extension ---
    VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceMeshShaderFeaturesEXT mesh{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT};
    VkPhysicalDeviceRayQueryFeaturesKHR ray{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceShaderImageAtomicInt64FeaturesEXT ia64{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_IMAGE_ATOMIC_INT64_FEATURES_EXT};
    MapPlacedFeatures placed{kStypeMapPlacedFeatures, nullptr, VK_FALSE, VK_FALSE, VK_FALSE};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f2.pNext = &f12;
    f12.pNext = &f13;
    void** tail = &f13.pNext;
    const auto chain = [&tail](auto& s) {
        *tail = &s;
        tail = &s.pNext;
    };
    if (has(VK_EXT_MESH_SHADER_EXTENSION_NAME)) chain(mesh);
    if (has(VK_KHR_RAY_QUERY_EXTENSION_NAME)) chain(ray);
    if (has(VK_EXT_SHADER_IMAGE_ATOMIC_INT64_EXTENSION_NAME)) chain(ia64);
    if (has("VK_EXT_map_memory_placed")) chain(placed);
    vkGetPhysicalDeviceFeatures2(pd, &f2);
    const VkPhysicalDeviceFeatures& f = f2.features;
    trace::line(kInfo, "stage=vulkan check=driver_features mesh_shader=%u task_shader=%u ray_query=%u bc=%u astc=%u int64=%u "
                "int16=%u float16=%u int8=%u buffer_atomic64=%u image_atomic64=%u",
                mesh.meshShader, mesh.taskShader, ray.rayQuery, f.textureCompressionBC, f.textureCompressionASTC_LDR,
                f.shaderInt64, f.shaderInt16, f12.shaderFloat16, f12.shaderInt8, f12.shaderBufferInt64Atomics,
                ia64.shaderImageInt64Atomics);
    trace::line(kInfo, "stage=vulkan check=driver_binding descriptor_indexing=%u runtime_arrays=%u "
                "buffer_device_address=%u scalar_layout=%u dynamic_rendering=%u timeline=%u draw_indirect_count=%u "
                "subgroup_size_control=%u",
                f12.descriptorIndexing, f12.runtimeDescriptorArray, f12.bufferDeviceAddress, f12.scalarBlockLayout,
                f13.dynamicRendering, f12.timelineSemaphore, f12.drawIndirectCount, f13.subgroupSizeControl);

    // Where the sparse heaps end on a driver: every one of the four is needed (VkContext::init).
    uint32_t nq = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, nullptr);
    std::vector<VkQueueFamilyProperties> qfs(nq);
    vkGetPhysicalDeviceQueueFamilyProperties(pd, &nq, qfs.data());
    const bool queue_sparse = std::any_of(qfs.begin(), qfs.end(), [](const VkQueueFamilyProperties& q) {
        return (q.queueFlags & VK_QUEUE_GRAPHICS_BIT) && (q.queueFlags & VK_QUEUE_SPARSE_BINDING_BIT);
    });
    trace::line(kInfo, "stage=vulkan check=driver_sparse binding=%u buffer=%u image2d=%u aliased=%u min_lod=%u queue=%d "
                "placed_map=%u placed_range=%u unmap_reserve=%u",
                f.sparseBinding, f.sparseResidencyBuffer, f.sparseResidencyImage2D, f.sparseResidencyAliased,
                f.shaderResourceMinLod, queue_sparse ? 1 : 0, placed.memoryMapPlaced, placed.memoryMapRangePlaced,
                placed.memoryUnmapReserve);

    // --- Memory ---
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    const auto type_with = [&mp](VkMemoryPropertyFlags want) {
        for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
            if ((mp.memoryTypes[i].propertyFlags & want) == want) return 1;
        }
        return 0;
    };
    VkDeviceSize largest = 0;
    for (uint32_t i = 0; i < mp.memoryHeapCount; ++i) largest = std::max(largest, mp.memoryHeaps[i].size);
    // The size a heap reports is a limit of the driver, not free memory.
    trace::line(kInfo, "stage=vulkan check=driver_memory heaps=%u largest_heap_mib=%llu types=%u device_mapped=%d cached=%d "
                "lazily_allocated=%d budget_ext=%d host_pointer_ext=%d host_image_copy_ext=%d",
                mp.memoryHeapCount, mib(largest), mp.memoryTypeCount,
                type_with(VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT),
                type_with(VK_MEMORY_PROPERTY_HOST_CACHED_BIT), type_with(VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT),
                has("VK_EXT_memory_budget"), has("VK_EXT_external_memory_host"), has("VK_EXT_host_image_copy"));

    // --- What the runtime uses of it for this game ---
    trace::line(kInfo, "stage=vulkan check=runtime_uses mesh_shader=0 ray_query=%d sparse_heaps=%d placed_maps=%d "
                "suballocation=%d lazily_allocated=0 budget_ext=0 host_pointer_ext=0 host_image_copy_ext=0",
                vk.supports_ray_query() ? 1 : 0, vk.sparse_heaps() ? 1 : 0, vk.placed_maps() ? 1 : 0,
                vk.suballocation_enabled() ? 1 : 0);
}

}  // namespace machlator::gfx::vk
