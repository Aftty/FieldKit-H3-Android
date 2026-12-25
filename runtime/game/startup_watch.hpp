#pragma once

// The thread behind the startup trace (core/startup_trace.hpp): what no single call can say. Until the first frame, what
// the start waits for; whether the first pictures are dark; which shaders run as stubs and why; and what memory is held,
// by whom. It only reads: counters of the Metal layer, /proc and the boot phase.

namespace machlator::gfx::vk {
class VkContext;
}

namespace machlator::game {

struct RunnerConfig;

struct StartupSettings {  // what is in force for this run, for the "stage=config" line
    bool low_memory = false;       // GameProfile::low_memory_mode
    bool steam_client = false;     // the launcher named Valve's client (steam_bridge_enabled)
    bool drm_free_refused = false; // it asked for the offline stand-in and the profile does not allow it
    bool share_no_copy = false;    // MACHLATOR_SHARE_NO_COPY=1; whether the driver can is VkContext::placed_maps
};

// Once the Vulkan context is up and before the game's images load. Nothing while the trace is off.
void start_startup_watch(const RunnerConfig& cfg, const gfx::vk::VkContext& vk, const StartupSettings& settings);
// Before the Vulkan context goes away (a start that failed).
void stop_startup_watch();

}  // namespace machlator::game
