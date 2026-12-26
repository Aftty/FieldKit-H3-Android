#pragma once

// What a render pass has to do with the one recorded in front of it, for the lines check=gpu_joins of the performance report
// (runtime/game/perf_report.hpp). Counting only: nothing here changes what is recorded, and it is counted whether or not
// MACHLATOR_JOIN_PASSES is on, so that a run with everything as it comes says what the switch could reach.
//
// Two passes in a row can be one (metal_runtime_rec_pass_join.inl) when they draw into the same attachments, the first keeps
// all of them and the second loads all of them. Each reason why not is a count of its own. And a pass without a draw that only
// clears could be the loadOp of the next one, if that loads what was cleared.
//
// metal_runtime*: not a part of the translator, whose shaders stay as they are. No Vulkan here (pass_facts_test.cpp).

#include <cstddef>
#include <cstdint>

namespace machlator::gfx::metal::pass_facts {

struct Pass {
    static constexpr uint32_t kMax = 9;  // eight colours, depth with stencil
    uint64_t views[kMax] = {};           // by attachment
    uint32_t n = 0;                      // 0 = no pass
    // A bit for each attachment.
    uint16_t loaded = 0;   // every aspect it has is loaded
    uint16_t cleared = 0;  // one of them is cleared
    uint16_t kept = 0;     // every aspect it has is stored
    bool special = false;  // queries, resolves, secondary command buffers, the screen, diagnostics: not to be joined
    uint64_t shape = 0;    // of the formats, the area and the layers
    uint32_t draws = 0;    // known at its end

    void add(uint64_t view, bool load, bool clear, bool keep) {
        if (n == kMax) return;
        const auto bit = static_cast<uint16_t>(1u << n);
        views[n++] = view;
        loaded |= load ? bit : 0;
        cleared |= clear ? bit : 0;
        kept |= keep ? bit : 0;
    }
    uint16_t all() const { return static_cast<uint16_t>((1u << n) - 1); }
};

enum class Next : uint8_t {
    kApart,      // the first of its command buffer, or a compute or blit encoder or a wait for an event lies in between
    kOther,      // other attachments
    kReady,      // one pass could hold both, unless a shader of the first writes memory (known only with the switch on)
    kClears,     // the same attachments, but the second clears one
    kUndefined,  // ... or does not say what is in it (MTLLoadActionDontCare)
    kDropped,    // ... or the first does not keep one
    kShape,      // ... or the formats, the area or the layers differ
    kSpecial,    // ... or one of the two is a kind of its own
    kCount
};
inline constexpr const char* kNextNames[] = {"apart", "other", "ready", "clears", "undefined", "dropped", "shape", "special"};

// `follows`: nothing was recorded between the two.
inline Next next(const Pass& before, const Pass& p, bool follows) {
    if (!follows || before.n == 0) return Next::kApart;
    if (before.n != p.n) return Next::kOther;
    for (uint32_t i = 0; i < p.n; ++i) {
        if (before.views[i] != p.views[i]) return Next::kOther;
    }
    if (before.special || p.special) return Next::kSpecial;
    if (before.shape != p.shape) return Next::kShape;
    if (before.kept != before.all()) return Next::kDropped;
    if (p.cleared) return Next::kClears;
    return p.loaded == p.all() ? Next::kReady : Next::kUndefined;
}

// Whether `before` did nothing but clear images that `p`, right behind it, loads.
inline bool folds(const Pass& before, const Pass& p, bool follows) {
    if (!follows || before.n == 0 || before.draws || before.special || p.special) return false;
    if (before.cleared != before.all() || before.kept != before.all()) return false;
    for (uint32_t i = 0; i < before.n; ++i) {
        bool found = false;
        for (uint32_t j = 0; j < p.n && !found; ++j) found = p.views[j] == before.views[i] && (p.loaded >> j & 1u);
        if (!found) return false;
    }
    return true;
}

}  // namespace machlator::gfx::metal::pass_facts
