#pragma once

// What the Vulkan driver of this phone offers and what the runtime made of it, as "FKH3 stage=vulkan" lines of the
// startup trace (core/startup_trace.hpp). Read only: it asks the driver, enables nothing, and nothing depends on it.

namespace machlator::gfx::vk {

class VkContext;

// Once, after VkContext::init. Nothing while the trace is off.
void trace_device_report(const VkContext& vk);

}  // namespace machlator::gfx::vk
