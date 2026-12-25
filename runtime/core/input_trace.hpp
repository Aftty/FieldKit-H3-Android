#pragma once

// By which ways the game asks for input: "FKH3 stage=input check=game_reads api=<name>", once for each. A pad that does
// nothing has two causes that look the same to the player: the game never asked for controllers this way, or it asked and
// got nothing. Header only, over the table of startup_trace.hpp: one relaxed load while the trace is off.

#include <atomic>
#include <cstdint>

#include "startup_trace.hpp"

namespace machlator::trace {

enum class InputApi : uint8_t {
    kControllers,     // +[GCController controllers]
    kPadConnect,      // an observer of GCControllerDidConnectNotification
    kExtendedPad,     // -[GCController extendedGamepad] / -physicalInputProfile / -capture: it reads the pad
    kPadHandlers,     // a value or pressed handler on the pad
    kHidManager,      // IOHIDManagerCreate
    kSteamInput,      // ISteamInput::Init
    kMouse,           // +[GCMouse mice]
    kKeyboard,        // +[GCKeyboard coalescedKeyboard]
    kCount,
};
constexpr const char* input_api_name(InputApi a) {
    switch (a) {
        case InputApi::kControllers: return "gc_controllers";
        case InputApi::kPadConnect: return "gc_connect_observer";
        case InputApi::kExtendedPad: return "gc_extended_gamepad";
        case InputApi::kPadHandlers: return "gc_pad_handlers";
        case InputApi::kHidManager: return "iokit_hid";
        case InputApi::kSteamInput: return "steam_input";
        case InputApi::kMouse: return "gc_mouse";
        case InputApi::kKeyboard: return "gc_keyboard";
        case InputApi::kCount: break;
    }
    return "unknown";
}

namespace detail {
inline std::atomic<uint32_t> g_input_apis{0};
}
inline void input_api(InputApi a) {
    if (!on()) return;
    const uint32_t bit = 1u << static_cast<uint32_t>(a);
    if (detail::g_input_apis.load(std::memory_order_relaxed) & bit) return;
    if (detail::g_input_apis.fetch_or(bit, std::memory_order_relaxed) & bit) return;
    line(LogLevel::Info, "stage=input check=game_reads api=%s", input_api_name(a));
}

}  // namespace machlator::trace
