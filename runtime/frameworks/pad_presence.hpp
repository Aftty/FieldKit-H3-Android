#pragma once

// Whether the virtual gamepad is there for the game, as GameController.framework tells it: on a Mac a controller that is
// switched off leaves +[GCController controllers] and GCControllerDidDisconnectNotification is posted; one that comes back
// is announced with GCControllerDidConnectNotification.
//
// Off for a game unless its profile asks for it (allow_pad_disconnect): the other games were tested with a pad that is
// there for good. The launcher says what the player has (nativeSetControllerPresent -> set_gamepad_present). A pad is only
// ever taken away after the launcher has named one: a launcher that never says a word leaves the game the pad it always had.
//
// No dependencies: tests/test_hitman/native_logic_test.cpp.

#include <atomic>
#include <cstdint>

namespace machlator::frameworks {

namespace detail {
inline std::atomic<bool> g_pad_can_disconnect{false};
}
inline void allow_pad_disconnect(bool on) { detail::g_pad_can_disconnect.store(on, std::memory_order_release); }
inline bool pad_can_disconnect() { return detail::g_pad_can_disconnect.load(std::memory_order_acquire); }

class PadPresence {
public:
    enum class Change { kNone, kConnected, kDisconnected };
    // Once a turn of the main run loop, with what the launcher said last.
    constexpr Change step(bool present) {
        named_ = named_ || present;
        if (!named_ || present == there_) return Change::kNone;
        there_ = present;
        return present ? Change::kConnected : Change::kDisconnected;
    }
    constexpr bool there() const { return there_; }

private:
    bool there_ = true;
    bool named_ = false;
};

// The keys held in `down` (macOS virtual key codes 0..127, one bit each) that have to go up when the player leaves the
// game: all but Caps Lock (57), whose "down" is a state of the keyboard and no finger. Calls up(key), returns how many.
template <class Up>
int release_keys(const uint64_t (&down)[2], Up&& up) {
    int n = 0;
    for (int half = 0; half < 2; ++half) {
        for (uint64_t bits = down[half]; bits != 0; bits &= bits - 1) {
            const auto key = static_cast<uint16_t>(half * 64 + __builtin_ctzll(bits));
            if (key == 57) continue;
            up(key);
            ++n;
        }
    }
    return n;
}

}  // namespace machlator::frameworks
