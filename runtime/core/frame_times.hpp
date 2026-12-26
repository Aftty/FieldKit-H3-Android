#pragma once

// How long frames take, counted so that it costs a frame one addition: a histogram that one thread fills and another one
// reads. An average hides what a player feels (one frame of 100 ms among sixty of 16), so the percentiles and the "1 % low"
// come from here (stage=performance lines, game/perf_report.hpp).
//
// Pure arithmetic without the rest of the runtime: tests/test_hitman runs it on a PC.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace machlator::perf {

// Steps of 0.1 ms up to 100 ms, then of 10 ms up to a second. A longer interval is no frame (a loading screen, a pause, the
// app in the background): counted on its own and left out of every average.
inline constexpr uint32_t kFineSteps = 1000, kCoarseSteps = 90, kSteps = kFineSteps + kCoarseSteps;
inline constexpr int64_t kFineNs = 100'000, kCoarseNs = 10'000'000, kGapNs = 1'000'000'000;

constexpr uint32_t step_of(int64_t ns) {
    if (ns < 0) return 0;
    const int64_t fine = ns / kFineNs;
    if (fine < kFineSteps) return static_cast<uint32_t>(fine);
    return std::min(kSteps - 1, kFineSteps + static_cast<uint32_t>((ns - kFineSteps * kFineNs) / kCoarseNs));
}
// The middle of a step, ms.
constexpr double step_ms(uint32_t step) {
    if (step < kFineSteps) return (step + 0.5) * 0.1;
    return 100.0 + (step - kFineSteps + 0.5) * 10.0;
}

// Runtime waits completed between two real game commits. Different threads can
// overlap. These totals cannot be subtracted from wall time to infer CPU cost.
struct WaitTotals {
    uint64_t gpu = 0, limit = 0, acquire = 0, overshoot = 0;
};
struct SlowFrame {
    int64_t ns = 0, cpu_ns = -1;
    WaitTotals waits;
};

struct Counts {
    SlowFrame slow;  // longest >=50 ms since the last game read, not cumulative
    std::array<uint32_t, kSteps> n{};
    uint64_t frames = 0, gaps = 0, sum_ns = 0;

    // What came since `before`. The counters wrap together, so the difference stays right.
    Counts since(const Counts& before) const {
        Counts d;
        for (uint32_t i = 0; i < kSteps; ++i) d.n[i] = n[i] - before.n[i];
        d.frames = frames - before.frames;
        d.gaps = gaps - before.gaps;
        d.sum_ns = sum_ns - before.sum_ns;
        return d;
    }
};

class Histogram {
public:
    void add(int64_t ns) {
        constexpr auto r = std::memory_order_relaxed;
        if (ns >= kGapNs) {
            gaps_.fetch_add(1, r);
            return;
        }
        n_[step_of(ns)].fetch_add(1, r);
        sum_ns_.fetch_add(static_cast<uint64_t>(std::max<int64_t>(ns, 0)), r);
        frames_.fetch_add(1, r);
    }
    void read(Counts& out) const {
        constexpr auto r = std::memory_order_relaxed;
        out.frames = frames_.load(r);
        out.gaps = gaps_.load(r);
        out.sum_ns = sum_ns_.load(r);
        for (uint32_t i = 0; i < kSteps; ++i) out.n[i] = n_[i].load(r);
    }

private:
    std::array<std::atomic<uint32_t>, kSteps> n_{};
    std::atomic<uint64_t> frames_{0}, gaps_{0}, sum_ns_{0};
};

// One serialized writer and a single report reader. Only a slow commit needs
// the lock, so the record and its histogram bin stay in the same window.
class GameIntervals {
public:
    void commit(int64_t now, int64_t cpu_ns, WaitTotals waits) {
        if (last_ > 0 && now >= last_) {
            const int64_t ns = now - last_;
            if (ns >= 50'000'000 && ns < kGapNs) {
                std::lock_guard lock(mutex_);
                if (ns > worst_.ns) {
                    worst_ = {ns, cpu_ns, {waits.gpu - previous_.gpu, waits.limit - previous_.limit,
                                           waits.acquire - previous_.acquire, waits.overshoot - previous_.overshoot}};
                }
                times_.add(ns);
            } else {
                times_.add(ns);
            }
        }
        last_ = now;
        previous_ = waits;
    }

    void read(Counts& out) {
        std::lock_guard lock(mutex_);
        times_.read(out);
        out.slow = worst_;
        worst_ = {};
    }

private:
    Histogram times_;
    int64_t last_ = 0;
    WaitTotals previous_;
    std::mutex mutex_;
    SlowFrame worst_;
};

struct Summary {
    uint64_t frames = 0, gaps = 0;
    double avg_ms = 0, p50_ms = 0, p95_ms = 0, p99_ms = 0, max_ms = 0;
    uint64_t ge25 = 0, ge50 = 0, ge100 = 0;  // cumulative slow intervals, histogram boundaries in ms
    double low1_fps = 0;        // the slowest hundredth of the frames as a frame rate (at least one frame)
    double near_median_pct = 0;  // frames within 2 ms of the median: how evenly they come
};

inline Summary summarize(const Counts& c) {
    Summary s;
    // From the steps and not from `frames`: a frame may be added while the counters are read.
    uint64_t total = 0;
    for (uint32_t v : c.n) total += v;
    s.frames = total;
    s.gaps = c.gaps;
    if (total == 0) return s;
    s.avg_ms = c.frames ? static_cast<double>(c.sum_ns) / 1e6 / static_cast<double>(c.frames) : 0.0;
    // The smallest step that at least `share` of the frames do not exceed.
    const auto percentile = [&](double share) {
        const auto want = static_cast<uint64_t>(share * static_cast<double>(total) + 0.999999);
        uint64_t seen = 0;
        for (uint32_t i = 0; i < kSteps; ++i) {
            seen += c.n[i];
            if (seen >= std::max<uint64_t>(want, 1)) return step_ms(i);
        }
        return step_ms(kSteps - 1);
    };
    s.p50_ms = percentile(0.50);
    s.p95_ms = percentile(0.95);
    s.p99_ms = percentile(0.99);
    uint64_t left = std::max<uint64_t>(1, total / 100);
    const uint64_t slowest = left;
    double sum = 0;
    for (uint32_t i = kSteps; i-- > 0 && left > 0;) {
        if (c.n[i] == 0) continue;
        if (s.max_ms == 0) s.max_ms = step_ms(i);
        const uint64_t take = std::min<uint64_t>(left, c.n[i]);
        sum += static_cast<double>(take) * step_ms(i);
        left -= take;
    }
    s.low1_fps = 1000.0 * static_cast<double>(slowest) / sum;
    uint64_t near = 0;
    for (uint32_t i = 0; i < kSteps; ++i) {
        if (!c.n[i]) continue;
        if (i >= step_of(25'000'000)) s.ge25 += c.n[i];
        if (i >= step_of(50'000'000)) s.ge50 += c.n[i];
        if (i >= step_of(100'000'000)) s.ge100 += c.n[i];
        const double d = step_ms(i) - s.p50_ms;
        if (d <= 2.0 && d >= -2.0) near += c.n[i];
    }
    s.near_median_pct = 100.0 * static_cast<double>(near) / static_cast<double>(total);
    return s;
}

// What a window says about where the time goes, all of it measured: shares of the average frame and of the window.
struct WhereFacts {
    double frame_ms = 0;       // average time between the game's frames
    double limit_ms = 0;       // slept for the frame rate limit (the player's or the thermal guard's), a frame
    double gpu_wait_ms = 0;    // the presenting thread waited for the GPU to finish the frame before
    double image_wait_ms = 0;  // ... for an image to draw into (the display holds them all)
    double gpu_busy_pct = -1;  // the GPU had work, share of the window; < 0 = not known
    double top_thread_pct = -1;  // the busiest thread's share of one core; < 0 = not known
    uint32_t effective_limit = 0;
};
// A few fast frames can hit the limiter in a GPU-heavy window. Only blame a known cap
// within 10% of its target frame time. Keep the old inference when no target is known.
inline const char* held_by(const WhereFacts& f) {
    if (f.frame_ms <= 0) return "unknown";
    const bool near_cap = !f.effective_limit || f.frame_ms * f.effective_limit <= 1100.0;
    if (near_cap && f.limit_ms >= 0.05 * f.frame_ms) return "limit";
    if (f.gpu_busy_pct >= 90) return "gpu";
    if (f.top_thread_pct >= 90) return "cpu_thread";
    if (f.image_wait_ms >= 0.2 * f.frame_ms) return "display";
    if (f.gpu_wait_ms >= 0.2 * f.frame_ms) return "gpu_wait";
    if (f.gpu_busy_pct < 0 && f.top_thread_pct < 0) return "unknown";
    return "mixed";
}

// One pass over a whole picture, in the order of a frame (get it with take_picture_passes, metal_api.hpp).
struct PicturePass {
    std::string name;
    char kind = 'd';  // 'd' = a draw's fragment function, 'c' = a kernel
    uint32_t w = 0, h = 0;
    uint32_t n = 1;  // so often in a row
};

// Which size of picture most of a frame's scene is drawn at: the passes with colour and depth, by their size, each counted by
// its draws. A shadow map has no colour, a post-processing pass no depth. Filled by the recording threads, read by one.
class SceneSizes {
public:
    static constexpr uint32_t kSlots = 16;
    void add(uint32_t w, uint32_t h, uint32_t draws) {
        if (w == 0 || h == 0 || draws == 0) return;
        const uint64_t key = uint64_t{w} << 32 | h;
        for (Slot& s : slots_) {
            uint64_t have = s.key.load(std::memory_order_relaxed);
            if (have == 0 && s.key.compare_exchange_strong(have, key, std::memory_order_relaxed)) have = key;
            if (have == key) {
                s.draws.fetch_add(draws, std::memory_order_relaxed);
                return;
            }
        }
    }
    struct Top {
        uint32_t w = 0, h = 0;
        double share_pct = 0;  // of the draws of all such passes since the last call
    };
    // Since the last call. One reader.
    Top take() {
        Top t;
        uint64_t all = 0, best = 0;
        for (uint32_t i = 0; i < kSlots; ++i) {
            const uint64_t key = slots_[i].key.load(std::memory_order_relaxed);
            if (key == 0) break;
            const uint64_t now = slots_[i].draws.load(std::memory_order_relaxed), d = now - seen_[i];
            seen_[i] = now;
            all += d;
            if (d <= best) continue;
            best = d;
            t.w = static_cast<uint32_t>(key >> 32);
            t.h = static_cast<uint32_t>(key);
        }
        if (all) t.share_pct = 100.0 * static_cast<double>(best) / static_cast<double>(all);
        return t;
    }

private:
    struct Slot {
        std::atomic<uint64_t> key{0}, draws{0};
    };
    std::array<Slot, kSlots> slots_{};
    std::array<uint64_t, kSlots> seen_{};
};

inline constexpr uint32_t kUpscaleDepth = 1, kUpscaleMotion = 2, kUpscaleReactive = 4, kUpscaleExposure = 8,
                          kUpscaleAutoExposure = 16, kUpscaleDepthReversed = 32, kUpscaleJitter = 64;
// What the Metal layer counts (get_frame_perf_facts, metal_api.hpp): totals since the start, so that two readings make a
// window.
struct Facts {
    int64_t now_ns = 0;  // steady clock
    // The game's frames (a frame its own frame generation made is counted apart), and what reached vkQueuePresentKHR.
    uint64_t generated_by_game = 0, generated_by_runtime = 0, generated_left_out = 0;
    uint64_t shown = 0, shown_generated = 0, present_failed = 0;
    uint64_t present_call_ns = 0, latency_ns = 0;  // over `shown`: inside the call / from the game's commit to its return
    // Waits of the game's threads that the runtime caused.
    uint64_t gpu_wait_ns = 0, late_start_ns = 0, limit_ns = 0, image_wait_ns = 0;
    uint64_t late_wakes = 0, limit_changes = 0;  // limiter wakes at least 1 ms late / user cap changes
    uint64_t standard_waits = 0, timer_waits = 0, fallback_waits = 0, overshoot_ns = 0;
    int64_t last_thermal_ns = 0;  // last drawable paced with an active thermal cap
    uint64_t queue_lock_waits = 0, queue_lock_ns = 0;
    uint64_t wait_completed = 0, wait_completed_ns = 0;  // -waitUntilCompleted of the game
    uint64_t present_thread_cpu_ns = 0, present_thread_frames = 0;  // CPU time of the thread that presents
    // GPU: the time it had work (from the CPU's side), and by timestamps (performance diagnostics only, else 0).
    uint64_t gpu_busy_ns = 0, gpu_timestamp_ns = 0, command_buffers = 0;
    uint64_t draws = 0, dispatches = 0, render_passes = 0, render_passes_split = 0;
    // Waits for events: command buffers cut at one / left whole, first parts submitted along with others, command buffers that
    // stood until their value was given and for how long. Barriers recorded, those of them with everything on one side, compute
    // encoders that went on without one behind the encoder before.
    uint64_t event_cuts = 0, event_uncut = 0, event_joined = 0, event_stood = 0, event_held_ns = 0;
    uint64_t barriers = 0, barriers_wide = 0, compute_joined = 0;
    // ... by reason (BarrierSite, metal_runtime_core_formats_barriers.inl), and those left out or narrowed by MACHLATOR_SPARE_BARRIERS=1.
    uint64_t barriers_by[9] = {}, barriers_spared = 0;
    uint64_t passes_joined = 0;  // MTLRenderCommandEncoders that went on in the pass before them (MACHLATOR_JOIN_PASSES)
    // Attachments of the render passes, area x texel: loaded, cleared, stored, dropped; of the stored ones those whose store
    // action was not known when the pass began. Bytes of blit encoders' copies.
    uint64_t att_load_bytes = 0, att_clear_bytes = 0, att_store_bytes = 0, att_drop_bytes = 0, att_late_bytes = 0, copy_bytes = 0;
    // ... and what the game named for them before the pass ended: to keep, to drop.
    uint64_t att_late_kept_bytes = 0, att_late_drop_bytes = 0;
    // Render passes by what they have to do with the pass in front of them (pass_facts::Next); joined ones that had to begin
    // their own after all; passes without a draw that clear nothing / something, and those of the latter whose images the next
    // pass loads.
    uint64_t pass_next[8] = {}, passes_parted = 0, passes_empty = 0, passes_cleared = 0, passes_fold = 0;
    // Passes with depth alone, their draws and the vertices of the direct ones; those of them that a vertex function with
    // outputs for a fragment stage draws without one, and vertices x such outputs. unread_trimmed: MACHLATOR_EMPTY_FRAGMENT=1.
    uint64_t depth_passes = 0, depth_draws = 0, depth_verts = 0, unread_draws = 0, unread_verts = 0, unread_outputs = 0;
    bool unread_trimmed = false;
    // The part of gpu_busy_ns in command buffers whose submission waits for the swapchain image, and how many they are.
    uint64_t gpu_screen_ns = 0, gpu_screen_n = 0;
    // Caches.
    uint64_t shaders_cached = 0, shaders_new = 0, shader_ns = 0;
    uint64_t pipelines_cached = 0, pipelines_new = 0, pipeline_ns = 0;
    uint64_t pipeline_waits = 0, pipeline_wait_ns = 0, draws_skipped = 0;
    uint64_t draws_deferred = 0, changed_samplers = 0;
    bool complete_draws = false, async_build = false;
    const char* filter_mode = "game";  // static literal
    uint64_t staging_new = 0, staging_reused = 0;
    // MetalFX, by encodes: temporal scalers, those of them that began without a history, spatial scalers, interpolators.
    uint64_t temporal = 0, temporal_reset = 0, spatial = 0, interpolated = 0;
    uint32_t temporal_inputs = 0;  // kUpscale* of the last temporal encode
    uint32_t upscaler = 0;         // what ran at it: 0 the port's own passes, 1 SGSR 2, 2 FSR 3.1, 3 FSR 4, 5 / 6 FSR 4 Lite
    uint32_t upscale_in_w = 0, upscale_in_h = 0, upscale_out_w = 0, upscale_out_h = 0;
    uint32_t present_upscaler = 0;  // of the finished picture at the last present: 0 none, 1 FSR 1, 2 SGSR 1
    // Sizes now, 0 = not known.
    uint32_t drawable_w = 0, drawable_h = 0, screen_w = 0, screen_h = 0;
    int64_t paced_ns = 0, refresh_ns = 0;  // the period a limit aims at (0 = none), one refresh of the display
    uint32_t fps_limit = 0, frame_gen = 0;  // the player's: frames a second / 0 off, 2, 3
    bool hdr_output = false;
    uint32_t thermal_cap_fps = 0;  // game frames a second the thermal guard holds the game to now, 0 = none
    int thermal_status = -1;     // AThermal_getCurrentThermalStatus, -1 = not known
    float thermal_headroom = 0;  // its 10 s forecast, 1.0 = throttling; NaN or negative = not known
};

}  // namespace machlator::perf
