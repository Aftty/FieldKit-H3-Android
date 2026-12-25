#pragma once

// Frame rates held as the phone gets warm, by steps (MACHLATOR_THERMAL_STEPS=1; without it the thermal guard has its one
// step, 30 fps from a headroom of 0.90). The figure is Android's forecast of the thermal headroom ten seconds ahead: 1.0 is
// where the system starts to throttle hard. Cooling down goes one step at a time and only after a while, so that the rate
// does not jump. The phone's own protection works as before underneath: this only asks for less work earlier.
//
// No dependencies: tests/test_hitman/native_logic_test.cpp.

#include <cstdint>

namespace machlator {

class ThermalSteps {
public:
    struct Step {
        float from;    // headroom at which it begins
        uint32_t fps;  // game frames a second at most
    };
    static constexpr Step kSteps[] = {{0.80f, 60}, {0.90f, 45}, {0.95f, 30}};
    static constexpr int kCount = sizeof(kSteps) / sizeof(kSteps[0]);
    static constexpr float kBack = 0.10f;                        // this much below its start a step ends
    static constexpr int64_t kStayNs = 20'000'000'000;           // the least time between two steps back

    // The cap for the headroom now (NaN: not known, nothing changes), 0 = none.
    constexpr uint32_t step(float headroom, int64_t now_ns) {
        if (headroom == headroom) {
            int up = level_;
            while (up < kCount && headroom >= kSteps[up].from) ++up;
            if (up > level_) {
                level_ = up;
                changed_ns_ = now_ns;
            } else if (level_ > 0 && headroom <= kSteps[level_ - 1].from - kBack && now_ns - changed_ns_ >= kStayNs) {
                --level_;
                changed_ns_ = now_ns;
            }
        }
        return cap();
    }
    constexpr uint32_t cap() const { return level_ > 0 ? kSteps[level_ - 1].fps : 0; }

private:
    int level_ = 0;
    int64_t changed_ns_ = 0;
};

}  // namespace machlator
