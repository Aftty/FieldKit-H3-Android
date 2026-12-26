#pragma once

// Where one frame's GPU time went, from the timestamps around each unit of its work: a render pass, a dispatch, the copies of a
// blit encoder (MACHLATOR_GPU_PASS_CHECK, metal_runtime_diag_gpu_pass.inl takes them, game/perf_report.hpp writes the lines).
//
// Sorting is by what a unit is made of, never by the name of a game's function: attachments, size, number of draws and its
// place in the frame. So the classes are a reading of the frame, not something the game said; the list of the longest units
// stands beside them for that reason.
//
// No Vulkan here: tests/test_hitman/gpu_units_test.cpp.

#include <algorithm>
#include <cstdint>
#include <vector>

namespace machlator::perf {

enum class UnitKind : uint8_t { kPass, kDispatch, kCopy, kUpscale, kPresent };

enum class GpuClass : uint8_t {
    kShadow,       // depth only, not in the proportions of the picture
    kDepth,        // depth only, in the proportions of the picture
    kGbuffer,      // three or more colours and a depth buffer, more than four draws
    kScene,        // colour and depth, more than four draws
    kScreen,       // four draws at most, or no depth buffer, before the frame's last kGbuffer / kScene pass: light, reflections
    kPost,         // ... behind it, four draws at most
    kUi,           // ... behind it, more draws
    kCompute,      // dispatches before the frame's last kGbuffer / kScene pass
    kPostCompute,  // ... behind it
    kCopy,
    kUpscale,
    kPresent,      // the runtime's own work on the finished picture
    kCount
};
inline constexpr const char* kGpuClassNames[] = {"shadow", "depth",        "gbuffer", "scene",   "screen", "post",
                                                 "ui",     "compute", "post_compute", "copy", "upscale", "present"};
static_assert(sizeof(kGpuClassNames) / sizeof(kGpuClassNames[0]) == static_cast<size_t>(GpuClass::kCount));

struct GpuUnit {
    UnitKind kind = UnitKind::kPass;
    bool depth = false;
    uint8_t colours = 0;
    uint32_t w = 0, h = 0;  // of the render target / threads of the dispatch, 0 = not known
    uint32_t draws = 0;     // draws, or dispatches of a concurrent encoder
    uint32_t chunk = 0;     // which VkCommandBuffer of the Metal one (a cut lies between two)
    uint64_t id = 0;        // first six bytes of a function's hash; 0 = many functions, or not known
    bool empty = false;       // copies: a blit encoder that recorded nothing
    bool first = false;       // dispatches: the first of its encoder
    bool joined = false;      // ... which went on where the encoder before ended
    bool concurrent = false;  // ... and is a concurrent one
    double begin_ns = 0, end_ns = 0;
    GpuClass cls = GpuClass::kCopy;  // classify()
};

// One command buffer of the frame; the buffers of a frame come in the order they were submitted.
struct GpuBuffer {
    double begin_ns = 0, end_ns = 0;
    std::vector<GpuUnit> units;
    uint32_t repeats = 0;  // wide barriers with no command since the one at the buffer's start
};

// Why a measured command buffer's times are not there. A frame with such a buffer is not counted: it would look shorter than it was.
enum class GpuLoss : uint8_t {
    kLate,    // it completed when its frame was closed
    kUnits,   // more units than there is room for
    kSlots,   // the ring of queries came round to it before it was read
    kUnread,  // the driver gave no result
    kCount,
    kNone = kCount
};

// What stood in front of the first dispatch of each compute encoder in its command buffer. Only kJoined goes on without a
// barrier for all. Behind another compute encoder: kEmpty, a blit encoder without a command in between; kCopiesOpen, the encoder
// before stood behind buffer copies, whose barrier for all the end of that encoder records along with its own; kMissed should be 0.
enum class GpuBefore : uint8_t { kStart, kPass, kCopy, kCut, kOther, kEmpty, kCopiesOpen, kMissed, kJoined, kCount };
inline constexpr const char* kGpuBeforeNames[] = {"start", "pass", "copy", "cut", "other", "empty", "copies_open", "missed", "joined"};
static_assert(sizeof(kGpuBeforeNames) / sizeof(kGpuBeforeNames[0]) == static_cast<size_t>(GpuBefore::kCount));

struct GpuReport {
    enum class State : uint8_t { kOff, kUnsupported, kOn };
    State state = State::kOff;
    uint32_t every = 0;   // one frame in so many is measured
    uint64_t frames = 0;  // measured frames; the rest are their sums, in ns
    double span_ns = 0;   // from a frame's first timestamp to its last
    double class_ns[static_cast<size_t>(GpuClass::kCount)] = {};
    uint64_t class_n[static_cast<size_t>(GpuClass::kCount)] = {};
    double gap_ns = 0;      // between two units of one VkCommandBuffer: barriers, layout changes, what is not counted as a unit
    double cut_ns = 0;      // ... where a cut for an event lies between them
    double outside_ns = 0;  // between two command buffers: other work of the queue, or none
    uint64_t cuts = 0;
    struct Top {
        GpuUnit unit;  // of the longest one; draws: the sum
        uint64_t n = 0;
        double ns = 0;
    };
    std::vector<Top> top;  // by ns, the longest first
    uint64_t lost[static_cast<size_t>(GpuLoss::kCount)] = {};  // command buffers
    uint64_t partial = 0;  // frames left out for one of those
    uint64_t flat = 0;     // frames left out because their timestamps do not move
    uint64_t encoders = 0, concurrent = 0, dispatches = 0;  // compute encoders with a dispatch, of the measured frames
    uint64_t before[static_cast<size_t>(GpuBefore::kCount)] = {};
    uint64_t repeats = 0;
};

inline bool picture_shaped(uint32_t w, uint32_t h, uint32_t screen_w, uint32_t screen_h) {
    if (!w || !h || !screen_w || !screen_h || uint64_t{w} * 4 < screen_w || uint64_t{h} * 4 < screen_h) return false;
    const int64_t a = static_cast<int64_t>(uint64_t{w} * screen_h), b = static_cast<int64_t>(uint64_t{h} * screen_w);
    return (a > b ? a - b : b - a) * 25 <= b;
}

inline void classify(std::vector<GpuBuffer>& frame, uint32_t screen_w, uint32_t screen_h) {
    const auto geometry = [&](const GpuUnit& u) {
        return u.kind == UnitKind::kPass && u.depth && u.colours > 0 && u.draws > 4 && picture_shaped(u.w, u.h, screen_w, screen_h);
    };
    size_t at = 0, last = 0;  // last: one past the frame's last pass of the scene
    for (const GpuBuffer& b : frame) {
        for (const GpuUnit& u : b.units) {
            ++at;
            if (geometry(u)) last = at;
        }
    }
    at = 0;
    for (GpuBuffer& b : frame) {
        for (GpuUnit& u : b.units) {
            const bool behind = ++at > last && last != 0;
            switch (u.kind) {
                case UnitKind::kDispatch: u.cls = behind ? GpuClass::kPostCompute : GpuClass::kCompute; break;
                case UnitKind::kCopy: u.cls = GpuClass::kCopy; break;
                case UnitKind::kUpscale: u.cls = GpuClass::kUpscale; break;
                case UnitKind::kPresent: u.cls = GpuClass::kPresent; break;
                case UnitKind::kPass:
                    if (u.colours == 0) {
                        u.cls = picture_shaped(u.w, u.h, screen_w, screen_h) ? GpuClass::kDepth : GpuClass::kShadow;
                    } else if (u.depth && u.draws > 4) {
                        u.cls = u.colours >= 3 ? GpuClass::kGbuffer : GpuClass::kScene;
                    } else {
                        u.cls = !behind ? GpuClass::kScreen : u.draws > 4 ? GpuClass::kUi : GpuClass::kPost;
                    }
                    break;
            }
        }
    }
}

// units[at]: the first dispatch of its encoder.
inline GpuBefore before_encoder(const std::vector<GpuUnit>& units, size_t at) {
    if (units[at].joined) return GpuBefore::kJoined;
    bool empty = false;
    for (size_t i = at; i-- > 0;) {
        const GpuUnit& u = units[i];
        if (u.chunk != units[at].chunk) return GpuBefore::kCut;
        switch (u.kind) {
            case UnitKind::kPass: return GpuBefore::kPass;
            case UnitKind::kDispatch:
                while (i > 0 && !units[i].first) --i;
                if (before_encoder(units, i) == GpuBefore::kCopy) return GpuBefore::kCopiesOpen;
                return empty ? GpuBefore::kEmpty : GpuBefore::kMissed;
            case UnitKind::kCopy:
                if (!u.empty) return GpuBefore::kCopy;
                empty = true;
                break;
            default: return GpuBefore::kOther;
        }
    }
    return units[at].chunk ? GpuBefore::kCut : GpuBefore::kStart;
}

// Sums frames up. One thread at a time.
class GpuFrames {
public:
    static constexpr size_t kMaxRows = 512;

    // Whether the frame counts. Its units have their class then.
    bool add(std::vector<GpuBuffer>& frame, uint32_t screen_w, uint32_t screen_h, bool whole = true) {
        if (frame.empty()) return false;
        if (!whole) return ++r_.partial, false;
        if (frame.back().end_ns <= frame.front().begin_ns) return ++r_.flat, false;
        classify(frame, screen_w, screen_h);
        ++r_.frames;
        double first = frame.front().begin_ns, reached = first;
        for (const GpuBuffer& b : frame) {
            r_.outside_ns += std::max(0.0, b.begin_ns - reached);
            double at = std::max(reached, b.begin_ns);
            uint32_t chunk = 0;
            r_.repeats += b.repeats;
            for (size_t i = 0; i < b.units.size(); ++i) {
                const GpuUnit& u = b.units[i];
                if (u.empty) continue;  // what little time it has is between the others
                if (u.kind == UnitKind::kDispatch) {
                    r_.dispatches += u.draws;
                    r_.encoders += u.first;
                    r_.concurrent += u.first && u.concurrent;
                    if (u.first) ++r_.before[static_cast<size_t>(before_encoder(b.units, i))];
                }
                const double gap = std::max(0.0, u.begin_ns - at);
                if (u.chunk != chunk) {
                    r_.cut_ns += gap;
                    r_.cuts += u.chunk - chunk;
                    chunk = u.chunk;
                } else {
                    r_.gap_ns += gap;
                }
                const double ns = std::max(0.0, u.end_ns - u.begin_ns);
                r_.class_ns[static_cast<size_t>(u.cls)] += ns;
                ++r_.class_n[static_cast<size_t>(u.cls)];
                note(u, ns);
                at = std::max(at, u.end_ns);
            }
            r_.gap_ns += std::max(0.0, b.end_ns - at);
            reached = std::max(at, b.end_ns);
        }
        r_.span_ns += reached - first;
        return true;
    }

    void lost(GpuLoss why, uint64_t buffers = 1) { r_.lost[static_cast<size_t>(why)] += buffers; }

    GpuReport take() {
        GpuReport out = std::move(r_);
        r_ = GpuReport{};
        std::sort(out.top.begin(), out.top.end(), [](const auto& a, const auto& b) { return a.ns > b.ns; });
        return out;
    }

private:
    void note(const GpuUnit& u, double ns) {
        for (GpuReport::Top& t : r_.top) {
            const GpuUnit& o = t.unit;
            if (o.cls != u.cls || o.id != u.id || o.w != u.w || o.h != u.h || o.colours != u.colours || o.depth != u.depth) continue;
            t.ns += ns;
            ++t.n;
            t.unit.draws += u.draws;
            return;
        }
        if (r_.top.size() < kMaxRows) r_.top.push_back({u, 1, ns});
    }
    GpuReport r_;
};

}  // namespace machlator::perf
