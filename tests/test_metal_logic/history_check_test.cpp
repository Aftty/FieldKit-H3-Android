// HistoryCheck: which targets count as carried over from the frame before.
#include <cstdio>

#include "graphics/metal/metal_runtime_history_check.hpp"
using machlator::gfx::metal::HistoryCheck;

static int g_bad = 0;
#define EXPECT(what, have, want)                                                                  \
    do {                                                                                          \
        if ((have) != (want)) {                                                                   \
            ++g_bad;                                                                              \
            std::printf("FAIL %s: %u, not %u\n", what, unsigned(have), unsigned(want));           \
        }                                                                                         \
    } while (0)

int main() {
    constexpr uint64_t kArea = 1920 * 1080;
    enum : uint64_t { kScene = 1, kDepth, kHistA, kHistB, kShadow, kBloom, kOther };
    HistoryCheck c;
    c.write(kShadow, 1, 4096, 4096, true);  // drawn once, read in every frame
    for (uint64_t f = 2; f <= 10; ++f) {
        const uint64_t now = f % 2 ? kHistA : kHistB, before = f % 2 ? kHistB : kHistA;
        HistoryCheck::Seen s;
        c.write(kScene, f, 1920, 1080, false);
        c.read(kShadow, f, kArea, s);
        c.read(kDepth, f, kArea, s);  // the depth of the frame before, until this frame's depth is drawn over it
        c.write(kDepth, f, 1920, 1080, true);
        c.read(kDepth, f, kArea, s);
        c.read(kScene, f, kArea, s);
        c.read(before, f, kArea, s);
        c.write(now, f, 1920, 1080, false);
        c.write(kBloom, f, 240, 135, false);
        c.read(kBloom, f, kArea, s);
        c.read(now, f, kArea, s);
        c.read(kOther, f, kArea, s);  // never a target
        if (f < 4) continue;
        EXPECT("same", s.same, 3u);
        EXPECT("prev", s.prev, 2u);
        EXPECT("prev_full", s.prev_full, 2u);
        EXPECT("prev_depth", s.prev_depth, 1u);
        EXPECT("older", s.older, 1u);
        EXPECT("w", s.w, 1920u);
    }
    // Without a temporal filter: nothing carried over. A small one is not a full one.
    HistoryCheck::Seen none, small;
    c.write(kScene, 20, 1920, 1080, false);
    c.read(kScene, 20, kArea, none);
    EXPECT("none", none.prev, 0u);
    c.write(kBloom, 20, 240, 135, false);
    c.read(kBloom, 21, kArea, small);
    EXPECT("small", small.prev, 1u);
    EXPECT("small full", small.prev_full, 0u);
    // A full table forgets what was not written for long, and keeps what was.
    HistoryCheck full;
    for (uint64_t i = 0; i < HistoryCheck::kMax; ++i) full.write(100 + i, 1, 8, 8, false);
    HistoryCheck::Seen late;
    full.write(5000, 2, 8, 8, false);  // no room yet
    full.read(5000, 2, kArea, late);
    EXPECT("no room", late.same, 0u);
    full.write(5000, 2 + HistoryCheck::kForget, 8, 8, false);
    full.read(5000, 2 + HistoryCheck::kForget, kArea, late);
    full.read(100, 2 + HistoryCheck::kForget, kArea, late);
    EXPECT("room again", late.same, 1u);
    EXPECT("forgotten", late.older, 0u);
    std::printf(g_bad ? "history check: FAILED\n" : "history check: ok\n");
    return g_bad != 0;
}
