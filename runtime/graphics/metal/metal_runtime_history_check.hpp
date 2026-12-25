// Which render targets a frame reads before it writes them: what the history of a temporal filter looks like from outside.
// No Vulkan or Metal here (tests/test_metal_logic/history_check_test.cpp). Not thread-safe: the caller has the lock.
#pragma once
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <unordered_map>

namespace machlator::gfx::metal {

class HistoryCheck {
public:
    static constexpr size_t kMax = 1024;     // targets remembered
    static constexpr uint64_t kForget = 600;  // frames without a write after which one may go

    struct Seen {
        uint32_t same = 0;        // first read in the frame came after a write in it: G-buffer, shadow map, bloom
        uint32_t prev = 0;        // last written in the frame before: a history, or the picture before for reflections
        uint32_t prev_full = 0;   // of those, the ones at least a quarter of the drawable in area
        uint32_t prev_depth = 0;  // of those, depth
        uint32_t older = 0;       // written earlier: caches, static shadow maps, look-up tables
        uint32_t w = 0, h = 0;    // the largest of prev
    };

    void write(uint64_t image, uint64_t frame, uint32_t w, uint32_t h, bool depth) {
        if (image == 0) return;
        if (targets_.size() >= kMax && !targets_.count(image)) {
            for (auto it = targets_.begin(); it != targets_.end();) {
                it = it->second.wrote + kForget < frame ? targets_.erase(it) : std::next(it);
            }
            if (targets_.size() >= kMax) return;
        }
        Target& t = targets_[image];
        t.wrote = frame;
        t.w = w;
        t.h = h;
        t.depth = depth;
    }

    // Only the first read of a target in a frame counts: a history that is read and then replaced is one, not both.
    void read(uint64_t image, uint64_t frame, uint64_t drawable_area, Seen& out) {
        const auto it = targets_.find(image);
        if (it == targets_.end() || it->second.looked == frame) return;
        Target& t = it->second;
        t.looked = frame;
        if (t.wrote >= frame) {
            ++out.same;
        } else if (t.wrote + 1 == frame) {
            ++out.prev;
            out.prev_depth += t.depth;
            const uint64_t area = uint64_t{t.w} * t.h;
            out.prev_full += area * 4 >= drawable_area;
            if (area > uint64_t{out.w} * out.h) out.w = t.w, out.h = t.h;
        } else {
            ++out.older;
        }
    }

private:
    struct Target {
        uint64_t wrote = 0, looked = UINT64_MAX;
        uint32_t w = 0, h = 0;
        bool depth = false;
    };
    std::unordered_map<uint64_t, Target> targets_;
};

}  // namespace machlator::gfx::metal
