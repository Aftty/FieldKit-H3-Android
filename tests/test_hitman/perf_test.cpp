// The arithmetic behind the stage=performance and stage=memory lines, and the thermal steps: known frames in, known lines
// out. Without the game, a phone or a GPU. Built by run_hitman_profile_test.py.

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <regex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "core/frame_times.hpp"
#include "core/logger.hpp"
#include "core/startup_trace.hpp"
#include "core/thermal_steps.hpp"
#include "game/perf_report.hpp"
#include "graphics/metal/render_policy.hpp"

namespace machlator {
void log_msg(LogLevel, const char*, const char*, ...) {}
}  // namespace machlator

using namespace machlator;

static int g_failed = 0;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            std::printf("FAIL line %d: %s\n", __LINE__, #c); \
            ++g_failed; \
        } \
    } while (0)
static bool near(double a, double b, double tol = 0.06) { return std::fabs(a - b) <= tol; }

constexpr int64_t kMs = 1'000'000;

static perf::Counts counts_of(std::initializer_list<std::pair<double, int>> frames) {
    perf::Histogram h;
    for (const auto& [ms, n] : frames) {
        for (int i = 0; i < n; ++i) h.add(static_cast<int64_t>(ms * 1e6));
    }
    perf::Counts c;
    h.read(c);
    return c;
}

static void times() {
    {
        perf::GameIntervals intervals;
        perf::Counts sample;
        intervals.commit(kMs, -1, {});
        intervals.commit(51 * kMs, -1, {1,2,3,4});
        intervals.read(sample);
        CHECK(sample.frames == 1 && sample.slow.ns == 50 * kMs && sample.slow.cpu_ns == -1);
        intervals.commit(67 * kMs, 4 * kMs, {10,20,30,40});
        intervals.commit(222 * kMs, 43 * kMs, {11,22,33,44});
        intervals.commit(282 * kMs, 18 * kMs, {90,90,90,90});
        intervals.commit(1282 * kMs, 35 * kMs, {});
        intervals.read(sample);
        CHECK(sample.frames == 4 && sample.gaps == 1 && sample.slow.ns == 155 * kMs);
        CHECK(sample.slow.cpu_ns == 43 * kMs && sample.slow.waits.gpu == 1 && sample.slow.waits.limit == 2);
        CHECK(sample.slow.waits.acquire == 3 && sample.slow.waits.overshoot == 4);
        intervals.commit(1332 * kMs - 1, 0, {});
        intervals.read(sample);
        CHECK(sample.frames == 5 && sample.slow.ns == 0);
    }
    // Ninety-nine frames of 16.6 ms and one of 100: the average hardly moves, the low one per cent is that frame.
    const perf::Summary s = perf::summarize(counts_of({{16.62, 99}, {100.5, 1}}));
    CHECK(s.frames == 100 && s.gaps == 0);
    CHECK(near(s.avg_ms, (99 * 16.62 + 100.5) / 100, 0.01));
    CHECK(near(s.p50_ms, 16.65) && near(s.p95_ms, 16.65) && near(s.p99_ms, 16.65));
    CHECK(near(s.max_ms, 105.0) && near(s.low1_fps, 1000.0 / 105.0, 0.01));
    CHECK(near(s.near_median_pct, 99.0, 0.01));
    // An even 30 fps.
    const perf::Summary e = perf::summarize(counts_of({{33.33, 300}}));
    CHECK(near(e.p95_ms, 33.35) && near(e.p99_ms, 33.35) && near(e.low1_fps, 1000.0 / 33.35, 0.01) && near(e.near_median_pct, 100));
    // Five of a hundred: the 95th percentile is still the usual frame, the 99th is not.
    const perf::Summary f = perf::summarize(counts_of({{8.33, 95}, {40.0, 5}}));
    CHECK(near(f.p95_ms, 8.35) && near(f.p99_ms, 40.05));
    // A loading screen is no frame, and nothing is made up without one.
    const perf::Summary g = perf::summarize(counts_of({{2500.0, 3}, {10.0, 1}}));
    CHECK(g.frames == 1 && g.gaps == 3 && near(g.avg_ms, 10.0, 0.01));
    CHECK(perf::summarize(perf::Counts{}).frames == 0 && perf::summarize(perf::Counts{}).low1_fps == 0);
    // The ends of the scale.
    CHECK(perf::step_of(-5) == 0 && perf::step_of(0) == 0 && perf::step_of(99'999'999) == 999 && perf::step_of(100 * kMs) == 1000);
    CHECK(perf::step_of(999 * kMs) == perf::kSteps - 1 && perf::step_of(INT64_MAX) == perf::kSteps - 1);
    // A window is the difference of two readings, also where a counter wraps.
    perf::Counts a, b;
    a.n[3] = 0xFFFFFFFE, b.n[3] = 2;
    a.frames = 10, b.frames = 14;
    CHECK(b.since(a).n[3] == 4 && b.since(a).frames == 4);
    // Written by one thread and read by another.
    perf::Histogram h;
    std::thread w([&h] {
        for (int i = 0; i < 100000; ++i) h.add(16 * kMs);
    });
    perf::Counts c;
    for (int i = 0; i < 50; ++i) h.read(c);
    w.join();
    h.read(c);
    CHECK(c.frames == 100000 && perf::summarize(c).frames == 100000);
}

static void rendering() {
    using namespace gfx::metal::render_policy;
    CHECK(Policy{}.use_pass_history(true));  // non-HITMAN
    CHECK(!hitman("", "").use_pass_history(true));
    CHECK(hitman("0", "bad").use_pass_history(true));
    CHECK(!hitman("0", "").use_pass_history(false));
    CHECK(hitman("1", "soft").filter == Filter::soft);
    CHECK(hitman("1", "fast").filter == Filter::fast);
    CHECK(hitman("1", "bad").filter == Filter::game);
    const auto proxy = capped_view(2, 0, 1);
    CHECK(proxy.omitted == 1 && proxy.skip == 2 && proxy.count == 1 && proxy.base == 0);
    const auto mixed = capped_view(3, 1, 4);
    CHECK(!mixed.omitted && mixed.skip == 2 && mixed.count == 2 && mixed.base == 0);
    const auto nested = capped_view(mixed.skip, 3, 1);
    CHECK(!nested.omitted && !nested.skip && nested.count == 1 && nested.base == 1);
    const Sampling base{true, true, true, false, 0, 15, false, -1, 8};
    auto s = base;
    CHECK(!adjust(Filter::game, s) && s.bias == -1 && s.anisotropy == 8);
    CHECK(adjust(Filter::soft, s) && s.mip_linear && s.bias == 0.5f && s.anisotropy == 8);
    s.bias = 1;
    CHECK(!adjust(Filter::soft, s) && s.bias == 1);
    s = base;
    CHECK(adjust(Filter::fast, s) && s.anisotropy == 2 && s.bias == -1 && !s.mip_linear);
    CHECK(!adjust(Filter::fast, s));
    for (const auto mode : {Filter::soft, Filter::fast}) {
        s = base; s.comparison_or_reduction = true; CHECK(!adjust(mode, s));
        s = base; s.normalized = false; CHECK(!adjust(mode, s));
        s = base; s.linear = false; CHECK(!adjust(mode, s));
        s = base; s.tiled = false; CHECK(!adjust(mode, s));
        s = base; s.max_lod = 0.25f; CHECK(!adjust(mode, s));
        s = base; s.min_lod = s.max_lod; CHECK(!adjust(mode, s));
    }
}

static void where() {
    using perf::held_by;
    const auto is = [](const perf::WhereFacts& f, const char* what) { return std::string(held_by(f)) == what; };
    CHECK(is({}, "unknown"));
    CHECK(is({.frame_ms = 17.28, .limit_ms = 1.06, .gpu_wait_ms = 6.57, .gpu_busy_pct = 95,
              .top_thread_pct = 48, .effective_limit = 120}, "gpu"));
    CHECK(is({.frame_ms = 17.28, .limit_ms = 1.06, .gpu_busy_pct = 95, .effective_limit = 60}, "limit"));
    CHECK(is({.frame_ms = 33.3, .limit_ms = 12, .gpu_busy_pct = 95, .top_thread_pct = 99}, "limit"));
    CHECK(is({.frame_ms = 33.3, .limit_ms = 1, .gpu_busy_pct = 95, .top_thread_pct = 99}, "gpu"));
    CHECK(is({.frame_ms = 33.3, .gpu_busy_pct = 60, .top_thread_pct = 97}, "cpu_thread"));
    CHECK(is({.frame_ms = 16.6, .image_wait_ms = 8, .gpu_busy_pct = 60, .top_thread_pct = 50}, "display"));
    CHECK(is({.frame_ms = 16.6, .gpu_wait_ms = 8, .gpu_busy_pct = 60, .top_thread_pct = 50}, "gpu_wait"));
    CHECK(is({.frame_ms = 16.6, .gpu_busy_pct = 60, .top_thread_pct = 50}, "mixed"));
    CHECK(is({.frame_ms = 16.6}, "unknown"));  // neither processor's load is known: not "mixed"
}

static void scene() {
    perf::SceneSizes s;
    CHECK(s.take().w == 0);
    s.add(960, 540, 900), s.add(480, 270, 90), s.add(0, 540, 1000), s.add(960, 540, 10);
    perf::SceneSizes::Top t = s.take();
    CHECK(t.w == 960 && t.h == 540 && near(t.share_pct, 91.0));
    s.add(1280, 720, 5);
    t = s.take();
    CHECK(t.w == 1280 && t.h == 720 && near(t.share_pct, 100));  // since the last look
    CHECK(s.take().w == 0);
    for (uint32_t i = 1; i <= 40; ++i) s.add(i, i, 1);  // more sizes than places: the rest is left out, nothing breaks
    CHECK(s.take().w != 0);
}

// What the launcher's reader takes (FieldNativeLog.kt): "stage=" and printable characters, 256 at most, each key once.
static bool reads(const std::string& l) {
    static const std::regex kLine("stage=[ -~]{1,250}");
    if (!std::regex_match(l, kLine) || l.size() > trace::kMaxText) return false;
    std::set<std::string> keys;
    size_t at = 0;
    while (at <= l.size()) {
        const size_t end = std::min(l.find(' ', at), l.size());
        const std::string part = l.substr(at, end - at);
        const size_t eq = part.find('=');
        if (eq == std::string::npos || eq == 0 || eq + 1 == part.size() || !keys.insert(part.substr(0, eq)).second) return false;
        at = end + 1;
    }
    return true;
}
static std::string value(const std::vector<std::string>& lines, const std::string& check, const std::string& key) {
    for (const std::string& l : lines) {
        if (l.rfind("stage=performance check=" + check + " ", 0) != 0) continue;
        const size_t at = l.find(" " + key + "=");
        if (at == std::string::npos) return "(no key)";
        const size_t from = at + key.size() + 2;
        return l.substr(from, l.find(' ', from) - from);
    }
    return "(no line)";
}

static void lines() {
    using game::performance_lines;
    game::PerfSample a, b;
    a.f.now_ns = 1'000 * kMs;
    b.f.now_ns = a.f.now_ns + 30'000 * kMs;
    CHECK(performance_lines("30s", a, b, {}, true).empty());  // no frame, no lines: the game is paused

    // Synthetic replay of a 540p Turnip window. Many skipped draws at load, none since.
    {
        auto before = a, after = b;
        before.f.draws_skipped = after.f.draws_skipped = 529;
        after.game = after.shown = counts_of({{17.28, 1738}});
        after.f.limit_ns = 1'060'000ull * 1738;
        after.f.gpu_wait_ns = 6'570'000ull * 1738;
        after.f.gpu_busy_ns = 16'400'000ull * 1738;
        after.f.fps_limit = 120;
        auto replay = performance_lines("30s", before, after, {.top_thread_pct = 48}, true);
        CHECK(value(replay, "frame", "held_by") == "gpu");
        CHECK(value(replay, "frame", "fps") == "57.9" && value(replay, "gpu", "busy_pct") == "95");
        CHECK(value(replay, "render", "skipped") == "0" && value(replay, "cache", "draws_skipped") == "529");
        after.f.thermal_cap_fps = 60;
        replay = performance_lines("30s", before, after, {}, true);
        CHECK(value(replay, "frame", "held_by") == "limit");
    }

    // Use rendered intervals, even if twice as many pictures were presented. Thresholds are
    // inclusive. A second or longer remains a gap. Catch a temporary cap between snapshots.
    {
        auto before = a, after = b;
        before.f.fps_limit = after.f.fps_limit = 60;
        before.f.late_wakes = 3;
        after.f.late_wakes = 5;
        after.game = counts_of({{16.67, 1790}, {24.99, 2}, {25, 3}, {50, 2}, {100, 1}, {1000, 1}});
        after.shown = counts_of({{8.33, 3600}});
        auto replay = performance_lines("30s", before, after, {}, true);
        CHECK(value(replay, "frame_budget", "frames") == "1798");
        CHECK(value(replay, "frame_budget", "ge25") == "6" && value(replay, "frame_budget", "ge50") == "3");
        CHECK(value(replay, "frame_budget", "ge100") == "1" && value(replay, "frame", "gaps") == "1");
        CHECK(value(replay, "frame_budget", "wake1") == "2");
        CHECK(value(replay, "frame_budget", "capped") == "0" && value(replay, "frame_budget", "changed") == "0");
        CHECK(value(replay, "limiter", "late_ms") == "unsupported");
        CHECK(value(replay, "slow_frame", "cpu_ms") == "(no line)");
        after.f.standard_waits = 1;
        before.f.timer_waits = 100;
        after.f.timer_waits = 107;
        after.f.fallback_waits = 2;
        after.f.overshoot_ns = 5 * kMs;
        after.game.slow = {100 * kMs, -1, {12 * kMs, 3 * kMs, 2 * kMs, 1 * kMs}};
        game::PerfExtra info;
        info.memory.add(0, 0, 0, 0, false);
        replay = performance_lines("30s", before, after, info, true);
        CHECK(value(replay, "limiter", "late_ms") == "0.50" && value(replay, "limiter", "sleeps") == "10");
        CHECK(value(replay, "limiter", "timerfd") == "7" && value(replay, "limiter", "fallback") == "2");
        CHECK(value(replay, "slow_frame", "cpu_ms") == "unsupported" && value(replay, "slow_frame", "wall_ms") == "100.00");
        CHECK(value(replay, "slow_frame", "gpu_wait_ms") == "12.00" && value(replay, "slow_frame", "late_ms") == "1.00");
        CHECK(value(replay, "memory_window", "swap_max") == "unsupported" && value(replay, "memory_window", "available_min") == "unsupported");
        info.memory.add(8192ull << 20, 1600ull << 20, 1700ull << 20, 0, true);
        info.memory.add(8192ull << 20, 1024ull << 20, 1500ull << 20, 0, false);
        info.memory.trims = 1;
        replay = performance_lines("30s", before, after, info, true);
        CHECK(value(replay, "memory_window", "available_min") == "1024" && value(replay, "memory_window", "rss_max") == "1700");
        CHECK(value(replay, "memory_window", "swap_max") == "0" && value(replay, "memory_window", "trims") == "1");
        for (const auto& row : replay) CHECK(reads(row));
        after.f.last_thermal_ns = before.f.now_ns + 1;
        after.f.limit_changes = 2;
        after.f.generated_by_game = 10;
        after.f.generated_by_runtime = 4;
        replay = performance_lines("30s", before, after, {}, true);
        CHECK(value(replay, "frame_budget", "capped") == "1" && value(replay, "frame_budget", "changed") == "1");
        CHECK(value(replay, "frame_budget", "generated") == "14");
        for (const auto& row : replay) CHECK(reads(row));
        CHECK(value(performance_lines("10min", before, after, {}, false), "frame_budget", "frames") == "(no line)");
    }

    // Thirty seconds of the picture the phone showed: 960x540 held to 30 fps.
    b.game = b.shown = counts_of({{33.33, 890}, {41.0, 10}});
    b.f.limit_ns = 900 * 12 * static_cast<uint64_t>(kMs);
    b.f.gpu_busy_ns = 900 * 18 * static_cast<uint64_t>(kMs);
    b.f.command_buffers = 2700, b.f.draws = 900 * 1800, b.f.shown = 900, b.f.fps_limit = 30;
    a.process_cpu_ns = 5, b.process_cpu_ns = 5 + 75'000 * static_cast<uint64_t>(kMs);
    b.f.shaders_cached = 900, b.f.shaders_new = 100;
    b.f.thermal_headroom = NAN;
    a.f.draws_skipped = 509; b.f.draws_skipped = 529;
    a.f.pipeline_waits = 8; b.f.pipeline_waits = 10;
    a.f.pipeline_wait_ns = 32 * kMs; b.f.pipeline_wait_ns = 35 * kMs;
    b.f.draws_deferred = 42;
    b.f.complete_draws = b.f.async_build = true;
    b.f.filter_mode = "soft"; b.f.changed_samplers = 7;
    game::PerfExtra x;
    x.top_thread = "render", x.top_thread_pct = 54;
    x.scene = {960, 540, 80};
    std::vector<std::string> l = performance_lines("30s", a, b, x, true);
    CHECK(l.size() == 16);
    CHECK(value(l, "render", "skipped") == "20" && value(l, "cache", "draws_skipped") == "529");
    CHECK(value(l, "render", "waits") == "2" && value(l, "render", "wait_ms") == "3.0");
    CHECK(value(l, "render", "deferred") == "42" && value(l, "render", "samplers_run") == "7");
    CHECK(value(l, "render", "complete") == "on" && value(l, "render", "filter") == "soft");
    for (const std::string& one : l) CHECK(reads(one));
    CHECK(value(l, "frame", "fps") == "29.9" && value(l, "frame", "out_fps") == "29.9" && value(l, "frame", "limit") == "30");
    CHECK(value(l, "frame", "held_by") == "limit" && value(l, "frame", "frames") == "900");
    CHECK(value(l, "cpu", "cores") == "2.50" && value(l, "cpu", "top") == "render" && value(l, "cpu", "thread_ms") == "unsupported");
    CHECK(value(l, "gpu", "busy_pct") == "54" && value(l, "gpu", "basis") == "queue" && value(l, "gpu", "submits") == "3.0");
    CHECK(value(l, "gpu", "clock") == "unsupported");  // no app may read it: said, not guessed
    CHECK(value(l, "thermal", "status") == "unsupported" && value(l, "thermal", "headroom") == "unsupported" && value(l, "thermal", "cap") == "off");
    CHECK(value(l, "cache", "shader_hit_pct") == "90.0" && value(l, "cache", "pipeline_hit_pct") == "unsupported");
    CHECK(value(l, "upscale", "kind") == "none" && value(l, "upscale", "scene") == "960x540" && value(l, "upscale", "drawable") == "unsupported");
    CHECK(value(l, "framegen", "state") == "off" && value(l, "framegen", "factor") == "0");
    CHECK(performance_lines("10min", a, b, {}, false).size() == 4);

    // Twice as many pictures shown as the game made: the two rates stay apart.
    b.shown = counts_of({{16.66, 1800}});
    b.f.frame_gen = 2, b.f.generated_by_runtime = 900, b.f.thermal_cap_fps = 45, b.f.thermal_status = 2, b.f.thermal_headroom = 0.91f;
    b.f.temporal = 900, b.f.upscaler = 2, b.f.temporal_reset = 1;
    b.f.temporal_inputs = perf::kUpscaleDepth | perf::kUpscaleMotion | perf::kUpscaleJitter;
    b.f.upscale_in_w = 640, b.f.upscale_in_h = 360, b.f.upscale_out_w = 960, b.f.upscale_out_h = 540;
    l = performance_lines("30s", a, b, x, true);
    CHECK(value(l, "frame", "fps") == "29.9" && value(l, "frame", "out_fps") == "60.0");
    CHECK(value(l, "framegen", "state") == "runtime" && value(l, "framegen", "generated") == "900");
    CHECK(value(l, "upscale", "by") == "fsr3.1" && value(l, "upscale", "in") == "640x360" && value(l, "upscale", "inputs") == "depth+motion+jitter");
    CHECK(value(l, "thermal", "status") == "moderate" && value(l, "thermal", "cap") == "45");

    // The longest lines a day of play could make are still read whole.
    perf::Facts big = b.f;
    const uint64_t day = 86'400'000 * static_cast<uint64_t>(kMs), many = 99'999'999;
    big.now_ns = static_cast<int64_t>(day);
    for (uint64_t* p : {&big.gpu_wait_ns, &big.late_start_ns, &big.limit_ns, &big.image_wait_ns, &big.queue_lock_ns, &big.wait_completed_ns,
                        &big.present_thread_cpu_ns, &big.gpu_busy_ns, &big.gpu_timestamp_ns, &big.present_call_ns, &big.latency_ns,
                        &big.shader_ns, &big.pipeline_ns, &big.pipeline_wait_ns}) *p = day;
    for (uint64_t* p : {&big.shown, &big.present_failed, &big.queue_lock_waits, &big.wait_completed, &big.present_thread_frames,
                        &big.command_buffers, &big.draws, &big.dispatches, &big.render_passes, &big.render_passes_split,
                        &big.shaders_cached, &big.shaders_new, &big.pipelines_cached, &big.pipelines_new, &big.pipeline_waits,
                        &big.draws_skipped, &big.staging_new, &big.staging_reused, &big.temporal, &big.temporal_reset,
                        &big.generated_by_game, &big.generated_left_out}) *p = many;
    big.temporal_inputs = 127, big.upscaler = 6, big.fps_limit = 120, big.thermal_status = 5;
    big.upscale_in_w = big.upscale_in_h = big.upscale_out_w = big.upscale_out_h = big.drawable_w = big.drawable_h = 16384;
    big.screen_w = big.screen_h = 16384, big.present_upscaler = 2, big.hdr_output = true;
    big.paced_ns = 33 * kMs, big.refresh_ns = 8 * kMs;
    game::PerfSample c;
    c.f = big;
    c.game = c.shown = b.game;
    c.process_cpu_ns = day * 8;
    a.process_cpu_ns = 1;
    x.top_thread = std::string(24, 'w'), x.top_thread_pct = 100, x.scene = {16384, 16384, 100};
    for (const char* span : {"600s", "30min"}) {
        for (const std::string& one : performance_lines(span, a, c, x, true)) {
            if (!reads(one)) std::printf("  %zu: %s\n", one.size(), one.c_str());
            CHECK(reads(one));
        }
    }
}

static void passes() {
    using game::pass_lines;
    CHECK(pass_lines({}, 1).empty());
    std::vector<std::string> l = pass_lines({{"TemporalAA_Resolve", 'c', 960, 540, 1}, {"bloom down", 'd', 480, 270, 3}, {"tonemap", 'd', 960, 540, 1}}, 77);
    CHECK(l.size() == 1 && reads(l[0]));
    CHECK(l[0] == "stage=graphics check=passes part=1/1 frame=77 smoothing=TemporalAA_Resolve listed=3/3 "
                  "names=c.TemporalAA_Resolve,bloom_down*3,tonemap");
    CHECK(pass_lines({{"tonemap", 'd', 1, 1, 1}}, 1)[0].find(" smoothing=none ") != std::string::npos);
    std::vector<perf::PicturePass> many(160, {std::string(300, 'x') + "\n ", 'c', 1, 1, 4'000'000'000u});
    many.back().name = "history_blend";  // past what the lines have room for, and still found
    l = pass_lines(many, ~0ull);
    CHECK(l.size() == 4);
    for (const std::string& one : l) CHECK(reads(one) && one.find("smoothing=history_blend") != std::string::npos);
    CHECK(pass_lines({{"", 'd', 1, 1, 1}}, 1).size() == 1 && reads(pass_lines({{"", 'd', 1, 1, 1}}, 1)[0]));
}

static void growth() {
    game::GrowthWatch leak, cache;
    game::GrowthWatch::Result r, s;
    for (uint64_t i = 1; i <= 5; ++i) {
        r = leak.add(1000 + 50 * i);
        CHECK(!r.full && !r.every_time);  // too early to say
    }
    r = leak.add(1300);
    CHECK(r.full && r.every_time && r.first == 1050 && r.last == 1300);
    r = leak.add(1300);  // one window that did not rise
    CHECK(r.full && !r.every_time && r.first == 1100);
    for (const uint64_t low : {1000, 1400, 1100, 1450, 1050, 1500, 1020}) s = cache.add(low);
    CHECK(s.full && !s.every_time);
}

static void thermal() {
    constexpr int64_t kS = 1'000'000'000;
    ThermalSteps t;
    int64_t now = 0;
    CHECK(t.step(0.5f, now) == 0 && t.step(NAN, now) == 0);
    CHECK(t.step(0.80f, now += 2 * kS) == 60);
    CHECK(t.step(0.78f, now += 60 * kS) == 60);  // still warm: no jumping back and forth
    CHECK(t.step(0.92f, now += 2 * kS) == 45);
    CHECK(t.step(1.05f, now += 2 * kS) == 30);
    CHECK(t.step(NAN, now += 60 * kS) == 30);    // not known: as it was
    CHECK(t.step(0.40f, now += 2 * kS) == 45);   // one step at a time ...
    CHECK(t.step(0.40f, now += 2 * kS) == 45);   // ... and not at once
    CHECK(t.step(0.40f, now += 20 * kS) == 60);
    CHECK(t.step(0.40f, now += 20 * kS) == 0);
    ThermalSteps jump;  // straight to the last one
    CHECK(jump.step(0.99f, 5) == 30 && jump.cap() == 30);
    CHECK(jump.step(0.10f, 10) == 30);
}

// A frame as the game makes them: shadows, a depth pass, the G-buffer, light, the scene, post-processing, the interface.
static perf::GpuUnit unit(perf::UnitKind kind, uint32_t colours, bool depth, uint32_t w, uint32_t h, uint32_t draws, double at,
                          double ms, uint32_t chunk = 0, uint64_t id = 0) {
    perf::GpuUnit u;
    u.kind = kind, u.colours = static_cast<uint8_t>(colours), u.depth = depth, u.w = w, u.h = h, u.draws = draws;
    u.chunk = chunk, u.id = id, u.begin_ns = at * 1e6, u.end_ns = (at + ms) * 1e6;
    return u;
}
static void gpu_units() {
    using perf::GpuClass, perf::UnitKind;
    const auto frame = [] {
        std::vector<perf::GpuBuffer> f(2);
        f[0].begin_ns = 0, f[0].end_ns = 20e6;
        f[0].units = {unit(UnitKind::kPass, 0, true, 2048, 2048, 300, 0, 3), unit(UnitKind::kPass, 0, true, 1280, 720, 200, 3, 1),
                      unit(UnitKind::kPass, 4, true, 1280, 720, 900, 4.5, 6),  // 0.5 ms of barriers before it
                      unit(UnitKind::kDispatch, 0, false, 1280, 720, 1, 12, 4, 1, 0xabc), unit(UnitKind::kCopy, 0, false, 0, 0, 0, 16, 1, 1),
                      unit(UnitKind::kPass, 1, false, 640, 360, 1, 17, 1, 1, 0x123)};
        f[1].begin_ns = 22e6, f[1].end_ns = 40e6;  // 2 ms with nothing of the game's
        f[1].units = {unit(UnitKind::kPass, 1, true, 1280, 720, 400, 22, 8), unit(UnitKind::kDispatch, 0, false, 640, 360, 1, 30, 2),
                      unit(UnitKind::kPass, 1, false, 1920, 1080, 1, 32, 3, 0, 0x123), unit(UnitKind::kPass, 1, false, 1920, 1080, 60, 35, 2)};
        return f;
    };
    perf::GpuFrames sum;
    CHECK(sum.take().frames == 0);
    for (int i = 0; i < 2; ++i) {
        auto f = frame();
        sum.add(f, 1920, 1080);
        const GpuClass want[2][6] = {{GpuClass::kShadow, GpuClass::kDepth, GpuClass::kGbuffer, GpuClass::kCompute, GpuClass::kCopy, GpuClass::kScreen},
                                     {GpuClass::kScene, GpuClass::kPostCompute, GpuClass::kPost, GpuClass::kUi}};
        for (size_t b = 0; b < 2; ++b) {
            for (size_t u = 0; u < f[b].units.size(); ++u) CHECK(f[b].units[u].cls == want[b][u]);
        }
    }
    perf::GpuReport r = sum.take();
    CHECK(sum.take().frames == 0 && r.frames == 2 && near(r.span_ns, 80e6, 1) && r.cuts == 2);
    CHECK(near(r.cut_ns, 3e6, 1) && near(r.outside_ns, 4e6, 1));  // 10.5 -> 12, 20 -> 22, both frames
    CHECK(near(r.gap_ns, 2 * (0.5 + 2 + 3) * 1e6, 1));            // before the G-buffer and at both ends
    double all = r.gap_ns + r.cut_ns + r.outside_ns;
    for (const double ns : r.class_ns) all += ns;
    CHECK(near(all, r.span_ns, 1));  // nothing is lost and nothing counted twice
    CHECK(r.top.size() == 10 && r.top[0].unit.cls == GpuClass::kScene && r.top[0].n == 2 && near(r.top[0].ns, 16e6, 1));

    CHECK(game::gpu_pass_lines("30s", {}).empty());  // off: no line
    r.state = perf::GpuReport::State::kUnsupported;
    std::vector<std::string> l = game::gpu_pass_lines("30s", r);
    CHECK(l.size() == 1 && l[0] == "stage=performance check=gpu_pass span=30s basis=unsupported");
    r.state = perf::GpuReport::State::kOn;
    r.every = 16;
    l = game::gpu_pass_lines("30s", r, 3);
    CHECK(l.size() == 4);  // the classes fit in one line here
    CHECK(l[0] == "stage=performance check=gpu_pass span=30s basis=timestamps every=16 frames=2 span_ms=40.00 shadow=3.00 depth=1.00 "
                  "gbuffer=6.00 scene=8.00 screen=1.00 post=3.00 ui=2.00 compute=4.00 post_compute=2.00 copy=1.00 between=9.00");
    CHECK(l[1] == "stage=performance check=gpu_pass span=30s top=1 class=scene ms=8.00 times=1.0 size=1280x720 colours=1 depth=1 draws=400 id=many");
    CHECK(l[3] == "stage=performance check=gpu_pass span=30s top=3 class=compute ms=4.00 times=1.0 size=1280x720 draws=1 id=000000000abc");
    // The largest line there can be still fits, in two parts.
    perf::GpuReport full = r;
    full.span_ns = 2e9;
    for (size_t i = 0; i < static_cast<size_t>(GpuClass::kCount); ++i) full.class_n[i] = 1, full.class_ns[i] = 1e9;
    const std::vector<std::string> two = game::gpu_pass_lines("600s", full, 0);
    CHECK(two.size() == 2 && two[1].find(" part=2 ") != std::string::npos && two[1].find(" between=") != std::string::npos);
    l.insert(l.end(), two.begin(), two.end());
    for (const std::string& one : l) CHECK(one.size() <= trace::kMaxText);

    game::PerfSample a, b;
    a.f.now_ns = 0, b.f.now_ns = 1'000'000'000;
    b.game = counts_of({{40, 25}});
    b.f.event_cuts = 50, b.f.event_uncut = 25, b.f.event_joined = 25, b.f.event_stood = 50, b.f.event_held_ns = 25 * 2'000'000;
    b.f.barriers = 2500, b.f.barriers_wide = 1000, b.f.compute_joined = 100;
    b.f.att_load_bytes = 25ull << 20, b.f.att_store_bytes = 50ull << 20, b.f.att_late_bytes = 25ull << 19;
    game::PerfExtra x;
    const auto find = [&](const char* check) {
        for (const std::string& one : game::performance_lines("30s", a, b, x, true)) {
            if (one.find(std::string("check=") + check + " ") != std::string::npos) return one;
        }
        return std::string();
    };
    CHECK(find("gpu_sync") == "stage=performance check=gpu_sync span=30s cuts=2.00 uncut=1.00 joined=1.00 stood=2.00 held_ms=2.00 "
                              "barriers=100.0 wide=40.0 compute_joined=4.00 passes_joined=0.0 gap_ms=unsupported cut_ms=unsupported outside_ms=unsupported");
    CHECK(find("bandwidth") == "stage=performance check=bandwidth span=30s basis=attachments load=1.0 clear=0.0 store=2.0 dropped=0.0 "
                               "store_unnamed=0.5 copies=0.0 sampled=unsupported counters=unsupported unit=MiB");
    // What the passes could share, depth without readers, stores named late, the screen's image: in every run.
    for (int i = 0; i < 8; ++i) b.f.pass_next[i] = 25u * (i + 1);
    b.f.passes_joined = 25, b.f.passes_parted = 5, b.f.passes_empty = 50, b.f.passes_cleared = 75, b.f.passes_fold = 1;
    CHECK(find("gpu_joins") == "stage=performance check=gpu_joins span=30s apart=1.00 other=2.00 ready=3.00 clears=4.00 undefined=5.00 dropped=6.00 "
                               "shape=7.00 special=8.00 joined=1.00 parted=0.20 empty=2.00 clear_only=3.00 clear_folds=0.04");
    CHECK(find("gpu_depth") == "stage=performance check=gpu_depth span=30s passes=0.00 draws=0.0 kverts=0.0 unread_draws=0.0 unread_kverts=0.0 "
                               "unread_outputs=0.00 trimmed=0");
    b.f.depth_passes = 100, b.f.depth_draws = 25 * 900, b.f.depth_verts = 25 * 1'500'000, b.f.unread_draws = 25 * 700;
    b.f.unread_verts = 25 * 1'200'000, b.f.unread_outputs = 25 * 1'200'000 * 5 / 2, b.f.unread_trimmed = true;
    CHECK(find("gpu_depth") == "stage=performance check=gpu_depth span=30s passes=4.00 draws=900.0 kverts=1500.0 unread_draws=700.0 "
                               "unread_kverts=1200.0 unread_outputs=2.50 trimmed=1");
    b.f.att_late_kept_bytes = 25ull << 18, b.f.att_late_drop_bytes = 25ull << 18;
    CHECK(find("gpu_stores") == "stage=performance check=gpu_stores span=30s basis=attachments unnamed=0.5 kept=0.2 dropped=0.2 unit=MiB");
    CHECK(find("gpu_queue") == "stage=performance check=gpu_queue span=30s busy_ms=unsupported screen_ms=0.00 screen_submits=0.00");
    b.f.gpu_busy_ns = 25 * 24'000'000ull, b.f.gpu_screen_ns = 25 * 3'500'000ull, b.f.gpu_screen_n = 25;
    CHECK(find("gpu_queue") == "stage=performance check=gpu_queue span=30s busy_ms=24.00 screen_ms=3.50 screen_submits=1.00");
    {
        // The longest there can be still fits.
        game::PerfSample big = b;
        for (uint64_t& v : big.f.pass_next) v = 25u * 9'999;
        big.f.passes_joined = big.f.passes_parted = big.f.passes_empty = big.f.passes_cleared = big.f.passes_fold = 25u * 9'999;
        for (const std::string& one : game::performance_lines("600s", a, big, x, true)) CHECK(one.size() <= trace::kMaxText);
    }
    x.gpu = r;
    CHECK(find("gpu_sync").ends_with("gap_ms=5.50 cut_ms=1.50 outside_ms=2.00"));
    // One in 50 frames is there to be seen: it used to be written as 0.0.
    b.f.compute_joined = 1;
    CHECK(find("gpu_sync").find("compute_joined=0.04 ") != std::string::npos);
    for (int i = 0; i < 9; ++i) b.f.barriers_by[i] = 25u * (i + 1);
    b.f.barriers_spared = 50;
    CHECK(find("gpu_barriers") == "stage=performance check=gpu_barriers span=30s compute=1.00 compute_in=2.00 finish=3.00 start=4.00 copy_in=5.00 "
                                  "copies=6.00 layout=7.00 init=8.00 host=9.00 spared=2.00");
    x.gpu = {};
    CHECK(find("gpu_barriers").empty());  // only with the check on
}

// What the dispatches are made of: MACHLATOR_GPU_DETAIL.
static void gpu_detail() {
    using perf::DetailImage;
    perf::GpuDetails sum;
    perf::DetailDispatch esm;
    esm.id = 0xdeb78e9a11efull;
    const auto set = [](uint32_t (&to)[3], uint32_t x, uint32_t y, uint32_t z) { to[0] = x, to[1] = y, to[2] = z; };
    set(esm.group, 16, 16, 1);
    set(esm.threads, 1536, 1536, 1);
    DetailImage in{.format = "Depth32Float", .w = 1536, .h = 1536, .slot = 7, .packed = DetailImage::kYes, .target = true};
    DetailImage to{.format = "R32Float", .w = 1536, .h = 1536, .layer = 4, .slot = 8, .access = DetailImage::kWrite,
                   .packed = DetailImage::kNo, .storage = true};
    esm.images = {in, to};
    perf::DetailDispatch other = esm;
    other.images[1].slot = 9;  // the next slice
    perf::DetailDispatch small;
    small.id = 0xabc;
    set(small.group, 8, 8, 1);
    perf::DetailDispatch tables = small;
    tables.id = 0xdef;
    tables.in_table = true;
    tables.images = {in};
    for (int frame = 0; frame < 2; ++frame) {
        std::vector<perf::DetailBuffer> f(1);
        // The second esm is the same work, as far as anyone can tell. small names no image: nothing says that it is the same;
        // neither do images that are not all known.
        f[0].dispatches = {esm, esm, other, small, small, tables, tables};
        if (frame == 0) {
            perf::DetailDraws& w = f[0].draws;
            w.draws[1] = 400, w.verts[1] = 2'000'000, w.cached_verts[1] = 1'000'000;
            w.draws[0] = 100, w.verts[0] = 500'000, w.pulled_verts[0] = 100'000, w.cached_index_verts[0] = 6000;
        }
        sum.add(f, {});
    }
    perf::GpuDetail d = sum.take();
    CHECK(sum.take().frames == 0 && d.frames == 2 && d.dispatches == 14 && d.rows.size() == 3 && d.left_out == 0);
    CHECK(d.rows[0].last.id == esm.id && d.rows[0].n == 6 && d.rows[0].same == 2 && d.rows[1].same == 0 && d.rows[2].same == 0);

    perf::GpuReport g;
    CHECK(game::gpu_detail_lines("30s", d, g).empty());  // nothing is measured
    g.state = perf::GpuReport::State::kOn;
    CHECK(game::gpu_detail_lines("30s", d, g).empty());  // off
    d.on = true;
    std::vector<std::string> l = game::gpu_detail_lines("30s", d, g);
    CHECK(l.size() == 7);  // all, three kinds, the images of two, the draws
    CHECK(l[0] == "stage=performance check=gpu_compute_detail span=30s frames=2 timing=shared dispatches=7.00 kinds=3 left_out=0");
    CHECK(l[1] == "stage=performance check=gpu_compute_detail span=30s top=1 id=deb78e9a11ef times=3.00 ms=unsupported group=16x16x1 "
                  "threads=1536x1536x1 same=1.00 waves=fixed images=2 tables=0");
    CHECK(l[2] == "stage=performance check=gpu_compute_images span=30s id=deb78e9a11ef part=1/1 "
                  "list=r/1536x1536/Depth32Float/m0+1/l0+1/t/compressed,w/1536x1536/R32Float/m0+1/l4+1/s/plain");
    CHECK(l[3] == "stage=performance check=gpu_compute_detail span=30s top=2 id=000000000abc times=2.00 ms=unsupported group=8x8x1 "
                  "threads=indirect same=0.00 waves=fixed images=0 tables=0");
    CHECK(l[6] == "stage=performance check=gpu_memory_access span=30s draws=250.0 kverts=1250.0 cached_kverts=500.0 cached_index_kverts=3.0 "
                  "pulled_kverts=50.0 depth_kverts=1000.0 depth_cached_kverts=500.0");
    // Each dispatch timed alone: the kind's own time, a measured frame.
    d.split = true;
    d.rows[0].last.free_waves = true;
    g.frames = 2;
    d.rows[0].timed = 6, d.rows[0].ns = 9e6;
    l = game::gpu_detail_lines("30s", d, g, 1);
    CHECK(l.size() == 4 && l[0].find(" timing=split ") != std::string::npos);
    CHECK(l[1].find(" times=3.00 ms=4.50 group=") != std::string::npos && l[1].find(" waves=driver ") != std::string::npos);
    // The largest there can be: the lines still fit, and the images go over as many as three.
    perf::GpuDetail big = d;
    big.rows.resize(1);
    perf::DetailDispatch& k = big.rows[0].last;
    set(k.group, 65535, 65535, 65535);
    set(k.threads, UINT32_MAX, UINT32_MAX, UINT32_MAX);
    k.images.assign(32, {.format = "a_format_with_a_very_long_name_indeed", .w = 16384, .h = 16384, .mips = 15, .layers = 2048,
                         .access = DetailImage::kReadWrite, .packed = DetailImage::kNo, .storage = true, .target = true});
    big.rows[0].n = big.dispatches = 99'999'999;
    for (uint64_t(&v)[2] : {std::ref(big.draws), std::ref(big.verts), std::ref(big.cached_verts), std::ref(big.cached_index_verts),
                            std::ref(big.pulled_verts)}) {
        v[0] = v[1] = 9'999'999'999ull;
    }
    l = game::gpu_detail_lines("600s", big, g);
    CHECK(l.size() == 6 && l[2].find(" part=1/3 ") != std::string::npos);
    for (const std::string& one : l) CHECK(one.size() <= trace::kMaxText);

    perf::GpuOptions o;
    CHECK(game::gpu_option_lines("30s", o).empty());
    o.asked = true;
    o.waves = "on", o.free_functions[0] = 120, o.kept_functions[0] = 3, o.free_functions[1] = 40, o.kept_functions[1] = 9;
    o.mip_storage = "other", o.mip_images[0] = 2, o.mip_images[1] = 11, o.mip_bytes[1] = 24ull << 20;
    o.shared_buffers = "uncached_large", o.shared_n[0] = 5, o.shared_n[1] = 900, o.shared_bytes[0] = 512ull << 20, o.shared_bytes[1] = 64ull << 20;
    l = game::gpu_option_lines("30s", o);
    CHECK(l.size() == 2);
    CHECK(l[0] == "stage=performance check=gpu_waves span=30s state=on free_fragment=120 kept_fragment=3 free_compute=40 kept_compute=9");
    CHECK(l[1] == "stage=performance check=gpu_memory_options span=30s mip_storage=other mip_plain=2 mip_plain_mib=0.0 mip_left=11 mip_left_mib=24.0 "
                  "shared_buffers=uncached_large shared_cached=900 shared_cached_mib=64.0 shared_uncached=5 shared_uncached_mib=512.0");
}

static perf::DetailImage image(uint64_t memory, perf::DetailImage::Access access, uint32_t mip = 0) {
    perf::DetailImage m{.format = "R32Float", .w = 1536, .h = 1536, .mip = mip, .slot = static_cast<uint32_t>(memory * 16 + mip), .memory = memory, .access = access};
    return m;
}
static perf::DetailDispatch dispatch(uint64_t id, uint32_t group, uint32_t threads, uint32_t unit = perf::DetailDispatch::kNoUnit) {
    perf::DetailDispatch d;
    d.id = id, d.unit = unit;
    d.group[0] = d.group[1] = group, d.group[2] = 1;
    d.threads[0] = d.threads[1] = threads, d.threads[2] = threads ? 1 : 0;
    d.looked.decoded = true;
    return d;
}
static perf::GpuUnit timed(double at, double ms, uint32_t dispatches = 1) {
    return unit(perf::UnitKind::kDispatch, 0, false, 64, 64, dispatches, at, ms);
}

// The dispatches and the times are of the same frames, whatever becomes of a frame.
static void gpu_detail_frames() {
    perf::GpuFrames times;
    perf::GpuDetails details;
    // What gpu_pass::close_frame_locked does with a frame.
    const auto close = [&](double ms, bool whole) {
        std::vector<perf::GpuBuffer> f(1);
        f[0].end_ns = ms * 1e6, f[0].units = {timed(0, 1)};
        std::vector<perf::DetailBuffer> d(1);
        d[0].dispatches = {dispatch(1, 8, 64, 0)};
        d[0].draws.draws[0] = 10;
        if (times.add(f, 1920, 1080, whole)) details.add(d, f);
    };
    close(5, true);
    close(5, false);  // a buffer is missing
    close(0, true);   // its timestamps stand still
    close(5, true);
    perf::GpuReport g = times.take();
    perf::GpuDetail d = details.take();
    CHECK(g.frames == 2 && g.partial == 1 && g.flat == 1 && d.frames == g.frames && d.dispatches == 2 && d.draws[0] == 20);
    CHECK(d.rows.size() == 1 && d.rows[0].timed == 2 && near(d.rows[0].ns, 2e6, 1));
    // The window behind it begins with nothing of this one.
    close(5, true);
    g = times.take(), d = details.take();
    CHECK(g.frames == 1 && d.frames == 1 && d.rows[0].n == 1 && d.rows[0].lists == 1);
}

// One kernel with two group sizes and by an indirect buffer: three kinds, each with its own time and not that of all three.
static void gpu_detail_groups() {
    perf::GpuDetails sum;
    std::vector<perf::GpuBuffer> t(1);
    t[0].units = {timed(0, 1), timed(1, 2), timed(3, 4), timed(7, 8, 2)};
    std::vector<perf::DetailBuffer> f(1);
    f[0].dispatches = {dispatch(0xabc, 8, 64, 0), dispatch(0xabc, 16, 64, 1), dispatch(0xabc, 8, 0, 2), dispatch(0xdef, 8, 64, 3), dispatch(0xdef, 8, 64, 3)};
    sum.add(f, t);
    perf::GpuDetail d = sum.take();
    d.on = d.split = true;
    CHECK(d.rows.size() == 4);
    const auto row = [&d](uint64_t id, uint32_t group, uint32_t threads) {
        for (const auto& r : d.rows) {
            if (r.last.id == id && r.last.group[0] == group && r.last.threads[0] == threads) return r;
        }
        return perf::GpuDetail::Row{};
    };
    CHECK(near(row(0xabc, 8, 64).ns, 1e6, 1) && near(row(0xabc, 16, 64).ns, 2e6, 1) && near(row(0xabc, 8, 0).ns, 4e6, 1));
    CHECK(row(0xdef, 8, 64).timed == 0);  // two in one unit: neither's time
    const std::vector<const perf::GpuDetail::Row*> by = d.by_time();
    CHECK(by.size() == 3 && by[0]->indirect() && by[1]->last.group[0] == 16);

    perf::GpuReport g;
    g.state = perf::GpuReport::State::kOn, g.frames = 1;
    std::vector<std::string> l = game::gpu_detail_lines("30s", d, g);
    CHECK(l[1].find(" id=000000000def ") != std::string::npos && l[1].find(" ms=unsupported ") != std::string::npos);
    int seen = 0;
    for (const std::string& one : l) {
        seen += one.find("id=000000000abc times=1.00 ms=1.00 group=8x8x1 threads=64x64x1") != std::string::npos;
        seen += one.find("id=000000000abc times=1.00 ms=2.00 group=16x16x1 threads=64x64x1") != std::string::npos;
        seen += one.find("id=000000000abc times=1.00 ms=4.00 group=8x8x1 threads=indirect") != std::string::npos;
    }
    CHECK(seen == 3);
    // By work the indirect one is last, by time first.
    l = game::gpu_compute_lines("30s", d, g);
    CHECK(l[0] == "stage=performance check=gpu_compute_row span=30s row=1 work=4 id=000000000abc variants=3 group=8x8x1 threads=indirect times=1.00 "
                  "timed=1.00 ms=4.00 pct=57.1");
    CHECK(l.size() == 9 && l[6].find(" row=4 work=1 id=000000000def variants=1 ") != std::string::npos && l[6].find(" timed=0.00 ms=unsupported pct=unsupported") != std::string::npos);
    // Without timestamps nothing is measured, and no number says otherwise.
    g.state = perf::GpuReport::State::kUnsupported;
    CHECK(game::gpu_detail_lines("30s", d, g).empty() && game::gpu_compute_lines("30s", d, g).empty());
}

// Encoders with several dispatches in one unit (no split): the few with a time come first, then the indirect ones by how often
// they come, and only then the large ones there is room for.
static void gpu_detail_sizeless() {
    perf::GpuDetails sum;
    std::vector<perf::GpuBuffer> t(1);
    t[0].units = {timed(0, 9, 50), timed(9, 1)};
    std::vector<perf::DetailBuffer> f(1);
    for (uint32_t i = 0; i < 40; ++i) f[0].dispatches.push_back(dispatch(0x100 + i, 8, 4096 - 8 * i, 0));
    for (uint32_t i = 0; i < 6; ++i) f[0].dispatches.insert(f[0].dispatches.end(), i + 1, dispatch(0xa00 + i, 8, 0, 0));
    f[0].dispatches.push_back(dispatch(0xb00, 8, 16, 1));
    sum.add(f, t);
    perf::GpuDetail d = sum.take();
    d.on = true;
    perf::GpuReport g;
    g.state = perf::GpuReport::State::kOn, g.frames = 1;
    std::string ids;
    for (const std::string& one : game::gpu_compute_lines("30s", d, g)) {
        if (one.find("check=gpu_compute_row ") != std::string::npos) ids += one.substr(one.find(" id=") + 13, 3) + " ";
    }
    CHECK(ids == "b00 a05 a04 a03 a02 100 101 102 103 104 105 106 107 108 109 10a ");
}

// What is not known never reads as nothing, and a poorer look does not take the place of a better one.
static void gpu_detail_known() {
    using perf::DetailImage;
    perf::GpuDetails sum;
    std::vector<perf::GpuBuffer> t(1);
    perf::GpuUnit shadow = unit(perf::UnitKind::kPass, 0, true, 1536, 1536, 9, 0, 1);
    shadow.cls = perf::GpuClass::kShadow;
    t[0].units = {shadow, timed(1, 1), timed(2, 1), timed(3, 1), timed(4, 1), timed(5, 1)};
    std::vector<perf::DetailBuffer> f(1);
    f[0].passes = {{0, 0, {5}}};
    perf::DetailDispatch make = dispatch(0x111, 8, 1536, 1);  // the map, squared
    make.images = {image(5, DetailImage::kRead), image(6, DetailImage::kWrite)};
    make.inputs = 77, make.inputs_known = true;
    perf::DetailDispatch again = make;
    again.unit = 2;
    perf::DetailDispatch blur = dispatch(0x222, 8, 1536, 3);
    blur.images = {image(6, DetailImage::kRead), image(6, DetailImage::kWrite, 1), image(9, DetailImage::kRead)};
    blur.looked.table = 3, blur.looked.writes = true;
    perf::DetailDispatch poor = blur;  // its table could not be read this time
    poor.unit = 4, poor.images.clear(), poor.looked.unread = 3, poor.in_table = true;
    perf::DetailDispatch level = dispatch(0x333, 8, 768, 5);
    level.images = {image(6, DetailImage::kRead, 1), image(6, DetailImage::kRead, 2)};
    level.looked.open = 1, level.in_table = true;
    f[0].dispatches = {make, again, blur, poor, level};
    sum.add(f, t);
    perf::GpuDetail d = sum.take();
    d.on = d.split = true;
    perf::GpuReport g;
    g.state = perf::GpuReport::State::kOn, g.frames = 1;
    std::string all;
    for (const std::string& one : game::gpu_compute_lines("30s", d, g)) all += one + "\n";
    const auto has = [&all](const char* what) {
        const bool found = all.find(what) != std::string::npos;
        if (!found) std::printf("no \"%s\" in\n%s", what, all.c_str());
        return found;
    };
    CHECK(has("id=000000000111 air=decoded images=2 direct=0 table=0 empty=0 gone=0 unread=0 open=0 listed=2.00 lists=1 writes=0 compared=2.00 repeats=1.00\n"));
    CHECK(has("id=000000000111 part=1/1 listed=2/2 list=r/1536x1536/R32Float/shadow,w/1536x1536/R32Float/output\n"));
    // The look that found all stays, and the other one is seen in `listed`. Nothing can be said about repeats.
    CHECK(has("id=000000000222 air=decoded images=3 direct=0 table=3 empty=0 gone=0 unread=0 open=0 listed=1.00 lists=2 writes=1 compared=0.00 repeats=unsupported\n"));
    CHECK(has("list=r/1536x1536/R32Float/cs_000000000111,w/1536x1536/R32Float/output,r/1536x1536/R32Float/unseen\n"));
    // By level: the one the kernel before wrote, and one that nobody wrote in the frame.
    CHECK(has("id=000000000333 air=decoded images=2 direct=0 table=0 empty=0 gone=0 unread=0 open=1 listed=0.00"));
    CHECK(has("list=r/1536x1536/R32Float/cs_000000000222,r/1536x1536/R32Float/unseen\n"));
    CHECK(has("check=gpu_memory_large span=30s min_mib=1 large_kverts=0.0 large_pct=unsupported depth_large_kverts=0.0 depth_large_pct=unsupported "
              "indexed_kverts=0.0 large_index_kverts=0.0 large_index_pct=unsupported\n"));
    // In the lines there were: the images of the good look, and `tables` where some are missing.
    all.clear();
    for (const std::string& one : game::gpu_detail_lines("30s", d, g)) all += one + "\n";
    CHECK(has("id=000000000222 times=2.00 ms=2.00 group=8x8x1 threads=1536x1536x1 same=0.00 waves=fixed images=3 tables=0\n"));
    CHECK(has("same=0.00 waves=fixed images=2 tables=1\n"));
}

// Half an hour of frames with ever new sizes: the sums go on, what there is no room for is said, and no line is cut.
static void gpu_detail_long() {
    perf::GpuDetails sum;
    std::vector<perf::GpuBuffer> t(1);
    t[0].units = {timed(0, 1), timed(1, 1)};
    constexpr uint32_t kFrames = 7000, kSizes = 200;
    for (uint32_t i = 0; i < kFrames; ++i) {
        std::vector<perf::DetailBuffer> f(1);
        f[0].dispatches = {dispatch(1, 8, 1024, 0), dispatch(2, 8, 8 + i % kSizes * 8, 1)};
        f[0].dispatches[0].images = {image(i + 1, perf::DetailImage::kRead)};
        f[0].draws.verts[0] = 40'000'000, f[0].draws.large_verts[0] = 30'000'000;
        f[0].draws.indexed_verts[0] = 40'000'000, f[0].draws.large_index_verts[0] = 10'000'000;
        sum.add(f, t);
    }
    perf::GpuDetail d = sum.take();
    constexpr uint64_t kRoom = perf::GpuDetail::kMaxRows;
    CHECK(d.frames == kFrames && d.dispatches == 2 * kFrames && d.rows.size() == kRoom && d.left_out == (kSizes - (kRoom - 1)) * (kFrames / kSizes));
    CHECK(d.rows[0].n == kFrames && d.rows[0].timed == kFrames && near(d.rows[0].ns, kFrames * 1e6, 1e3) && d.rows[0].lists == perf::GpuDetail::kMaxLists);
    d.on = true;
    perf::GpuReport g;
    g.state = perf::GpuReport::State::kOn, g.frames = kFrames;
    std::vector<std::string> l = game::gpu_compute_lines("30s", d, g);
    CHECK(l[1].find(" lists=64+ ") != std::string::npos);
    CHECK(l.back().find(" large_kverts=30000.0 large_pct=75.0 ") != std::string::npos && l.back().find(" large_index_pct=25.0") != std::string::npos);
    // The largest there can be.
    for (perf::GpuDetail::Row& r : d.rows) {
        perf::DetailDispatch& k = r.last;
        for (int i = 0; i < 3; ++i) k.group[i] = 65535, k.threads[i] = UINT32_MAX;
        k.images.assign(64, {.format = "a_format_with_a_very_long_name_indeed", .w = 16384, .h = 16384, .access = perf::DetailImage::kReadWrite});
        for (uint32_t i = 0; i < 64; ++i) k.images[i].w -= i;
        r.peers.assign(64, {perf::DetailPeer::kKernel, perf::GpuClass::kCompute, 0xffffffffffffull});
        k.looked = {true, 128, 64, 128, 128, 64, 64, true};
        r.n = r.listed = r.compared = r.repeats = r.timed = 999ull * kFrames, r.ns = 99999e6 * kFrames;
    }
    for (int i = 0; i < 2; ++i) {
        for (uint64_t* v : {d.verts, d.large_verts, d.indexed_verts, d.large_index_verts}) v[i] = 9'999'999'999ull * kFrames;
    }
    l = game::gpu_compute_lines("600s", d, g);
    CHECK(l.size() == 16 * (2 + 3) + 1);
    for (const std::string& one : l) {
        CHECK(one.size() <= trace::kMaxText);
        if (one.size() > trace::kMaxText) std::printf("%zu %s\n", one.size(), one.c_str());
    }
}

// The options' line of a long run did not fit, and its last number was cut to another one (123456.0 to 1).
static void gpu_option_lengths() {
    perf::GpuOptions o;
    o.asked = true, o.waves = "unsupported", o.mip_storage = "plain", o.shared_buffers = "uncached_large";
    o.free_functions[0] = o.free_functions[1] = o.kept_functions[0] = o.kept_functions[1] = 999'999'999;
    o.mip_images[0] = o.mip_images[1] = 123'456, o.shared_n[0] = o.shared_n[1] = 12'345'678;
    o.mip_bytes[0] = o.mip_bytes[1] = o.shared_bytes[0] = o.shared_bytes[1] = 123'456ull << 20;
    std::vector<std::string> l = game::gpu_option_lines("30s", o);
    CHECK(l.size() == 3 && l[0].size() <= trace::kMaxText);
    CHECK(l[1] == "stage=performance check=gpu_memory_options span=30s part=1/2 mip_storage=plain mip_plain=123456 mip_plain_mib=123456.0 mip_left=123456 "
                  "mip_left_mib=123456.0");
    CHECK(l[2] == "stage=performance check=gpu_memory_options span=30s part=2/2 shared_buffers=uncached_large shared_cached=12345678 "
                  "shared_cached_mib=123456.0 shared_uncached=12345678 shared_uncached_mib=123456.0");
    // One character less than too long stays the line it always was; what comes out is what went in.
    const auto of = [&o](uint64_t n) { return o.shared_n[0] = n, game::gpu_option_lines("30s", o); };
    o.mip_images[0] = o.mip_images[1] = 1, o.shared_n[1] = 1, o.mip_bytes[0] = o.mip_bytes[1] = 1ull << 20;
    uint64_t n = 1;
    while (n < 1'000'000'000'000'000'000ull && of(n).size() == 2) n *= 10;
    CHECK(of(n).size() == 3 && of(n / 10).size() == 2 && of(n / 10)[1].size() == trace::kMaxText);
    CHECK(of(n)[2].find(" shared_uncached_mib=123456.0") != std::string::npos && of(n / 10)[1].find(" shared_uncached_mib=123456.0") != std::string::npos);
}

// Samples that are not there must not read as short times.
static void gpu_samples() {
    using perf::GpuBefore, perf::GpuLoss, perf::UnitKind;
    const auto pass = [](double at, uint32_t chunk = 0) { return unit(UnitKind::kPass, 1, true, 1280, 720, 9, at, 1, chunk); };
    const auto copy = [](double at, bool empty) {
        perf::GpuUnit u = unit(UnitKind::kCopy, 0, false, 0, 0, 0, at, 0.5);
        u.empty = empty;
        return u;
    };
    const auto run = [](double at, bool first, bool joined = false, uint32_t chunk = 0) {
        perf::GpuUnit u = unit(UnitKind::kDispatch, 0, false, 64, 1, 1, at, 0.5, chunk);
        u.first = first, u.joined = joined;
        return u;
    };
    perf::GpuFrames sum;
    const auto add = [&](std::vector<perf::GpuUnit> units, double ms, bool whole = true) {
        std::vector<perf::GpuBuffer> f(1);
        f[0].end_ns = ms * 1e6, f[0].units = std::move(units), f[0].repeats = 1;
        sum.add(f, 1920, 1080, whole);
    };
    // A buffer of the frame is missing; timestamps that stand still; nothing but those: no milliseconds at all.
    add({pass(0)}, 5, false);
    add({pass(0)}, 0);
    sum.lost(GpuLoss::kUnits);
    sum.lost(GpuLoss::kSlots, 3);
    perf::GpuReport r = sum.take();
    r.state = perf::GpuReport::State::kOn, r.every = 16;
    std::vector<std::string> l = game::gpu_pass_lines("30s", r), m = game::gpu_sample_lines("30s", r);
    CHECK(l.size() == 1 && l[0] == "stage=performance check=gpu_pass span=30s basis=timestamps every=16 frames=0");
    CHECK(m.size() == 1 && m[0] == "stage=performance check=gpu_samples span=30s every=16 frames=0 partial=1 flat=1 late=0 units=1 slots=3 unread=0");

    using B = GpuBefore;
    const auto n = [&](B w) { return r.before[static_cast<size_t>(w)]; };
    add({run(0, true), run(1, false), copy(2, true), run(3, true), copy(4, false), copy(5, true), run(6, true), run(6.5, false), run(7, true), run(7.5, true, true), run(8, true),
         pass(9), copy(10, true), run(11, true), run(12, true, false, 1), unit(UnitKind::kUpscale, 0, false, 0, 0, 0, 13, 1, 1), run(14, true, false, 1)}, 16);
    r = sum.take();
    CHECK(r.frames == 1 && r.partial == 0 && r.encoders == 9 && r.dispatches == 11 && r.repeats == 1);
    CHECK(n(B::kStart) == 1 && n(B::kEmpty) == 1 && n(B::kCopy) == 1 && n(B::kJoined) == 1 && n(B::kMissed) == 1 && n(B::kPass) == 1 &&
          n(B::kCut) == 1 && n(B::kOther) == 1 && n(B::kCopiesOpen) == 1);
    CHECK(r.class_n[static_cast<size_t>(perf::GpuClass::kCopy)] == 1);  // the empty ones are no copies
    double all = r.gap_ns + r.cut_ns + r.outside_ns;
    for (const double ns : r.class_ns) all += ns;
    CHECK(near(all, r.span_ns, 1));

    CHECK(game::gpu_sample_lines("30s", {}).empty());
    r.state = perf::GpuReport::State::kUnsupported;
    CHECK(game::gpu_sample_lines("30s", r).empty());
    r.state = perf::GpuReport::State::kOn, r.every = 100000, r.frames = 1;
    for (uint64_t& v : r.before) v = 99;  // each a frame
    r.encoders = r.concurrent = r.repeats = 99, r.dispatches = 999;
    for (const std::string& one : game::gpu_sample_lines("600s", r)) CHECK(one.size() <= trace::kMaxText);
}

int main() {
    times();
    gpu_units();
    gpu_detail();
    gpu_detail_frames();
    gpu_detail_groups();
    gpu_detail_sizeless();
    gpu_detail_known();
    gpu_detail_long();
    gpu_option_lengths();
    gpu_samples();
    where();
    rendering();
    scene();
    lines();
    passes();
    growth();
    thermal();
    if (g_failed == 0) std::printf("performance report: OK\n");
    return g_failed != 0;
}
