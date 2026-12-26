// metal_runtime.cpp, part: what the stage=performance and stage=graphics lines count (get_frame_perf_facts,
// get_shader_stub_uses; written by game/startup_watch.cpp).
// Included by metal_runtime.cpp inside its anonymous namespace, at this point of the file: one translation unit,
// so everything above in metal_runtime.cpp and its earlier parts is visible here (docs/runtime-audit.md,
// phase 5: split without changing the compiled code).

// The game's frames and what the screen got of them (perf::Facts, collect_frame_perf).
namespace frame_perf {
std::atomic<bool> g_on{false};
inline bool on() { return g_on.load(std::memory_order_relaxed); }
perf::GameIntervals g_game;
perf::Histogram g_shown;
std::atomic<uint64_t> g_overshoot_ns{0};
perf::WaitTotals wait_totals();
perf::SceneSizes g_scene;
std::atomic<uint64_t> g_generated_by_game{0};
std::atomic<uint64_t> g_shown_n{0}, g_shown_generated{0}, g_failed{0}, g_call_ns{0}, g_latency_ns{0};
std::atomic<uint64_t> g_waits_ns[4]{};  // by stage0::PaceKind
std::atomic<uint64_t> g_thread_cpu_ns{0}, g_thread_frames{0};

// A present of the game was committed at `now` (steady clock); `generated`: its own frame generation made the picture.
// One thread at a time (present_after_commit's lock).
void game_frame(int64_t now, bool generated) {
    if (!on()) return;
    if (generated) {
        g_generated_by_game.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    static int64_t s_cpu = 0;
    static pthread_t s_thread{};
    timespec ts{};
    const bool read_cpu = clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0;
    const int64_t cpu = read_cpu ? static_cast<int64_t>(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec : 0;
    const bool same = s_cpu != 0 && pthread_equal(s_thread, pthread_self());
    const int64_t elapsed = same && cpu >= s_cpu && cpu - s_cpu < perf::kGapNs ? cpu - s_cpu : -1;
    g_game.commit(now, elapsed, wait_totals());
    if (elapsed > 0) {
        g_thread_cpu_ns.fetch_add(static_cast<uint64_t>(elapsed), std::memory_order_relaxed);
        g_thread_frames.fetch_add(1, std::memory_order_relaxed);
    }
    s_thread = pthread_self();
    s_cpu = cpu;
}

// vkQueuePresentKHR was called at `at` and took `call_ns`; the game committed the frame at `commit`. The pacer's thread.
void shown(int64_t at, int64_t call_ns, int64_t commit, bool generated, bool ok) {
    if (!on()) return;
    constexpr auto r = std::memory_order_relaxed;
    if (!ok) {
        g_failed.fetch_add(1, r);
        return;
    }
    static int64_t s_last = 0;
    if (s_last != 0) g_shown.add(at - s_last);
    s_last = at;
    g_shown_n.fetch_add(1, r);
    if (generated) g_shown_generated.fetch_add(1, r);
    g_call_ns.fetch_add(static_cast<uint64_t>(std::max<int64_t>(call_ns, 0)), r);
    g_latency_ns.fetch_add(static_cast<uint64_t>(std::max<int64_t>(at + call_ns - commit, 0)), r);
}
}  // namespace frame_perf

// Which functions that run as stubs the game uses (get_shader_stub_uses). Only a stub gets here, so the lock costs nothing.
namespace stub_use {
struct Use {
    std::string hash;
    uint64_t n = 0;
    uint32_t w = 0, h = 0;
};
std::mutex g_mtx;
std::unordered_map<const void*, Use> g_uses MLR_GUARDED_BY(g_mtx);
void note(const void* fn, const std::string& hash, uint32_t w, uint32_t h) {
    std::lock_guard lock(g_mtx);
    if (g_uses.size() >= 256 && !g_uses.count(fn)) return;
    Use& u = g_uses[fn];
    if (u.n++ == 0 || u.hash != hash) u.hash = hash, u.w = w, u.h = h;
}
}  // namespace stub_use

// The MTLSamplerStates the game made (get_texture_fill). Bias in 1/256 levels.
namespace sampler_facts {
std::atomic<uint32_t> g_made{0}, g_biased{0}, g_least{0};
std::atomic<int32_t> g_low{0}, g_high{0};
void note(float bias, float lod_min) {
    g_made.fetch_add(1, std::memory_order_relaxed);
    if (lod_min > 0) g_least.fetch_add(1, std::memory_order_relaxed);
    if (bias == 0) return;
    g_biased.fetch_add(1, std::memory_order_relaxed);
    const int32_t b = static_cast<int32_t>(std::clamp(bias, -16.0f, 16.0f) * 256.0f);
    for (int32_t v = g_low.load(std::memory_order_relaxed); b < v && !g_low.compare_exchange_weak(v, b);) {}
    for (int32_t v = g_high.load(std::memory_order_relaxed); b > v && !g_high.compare_exchange_weak(v, b);) {}
}
}  // namespace sampler_facts

// Which functions drew or computed over a whole picture in one frame, in their order: the post-processing, by name
// (take_picture_passes). Off but for the frame that was asked for: then a pass or dispatch costs one relaxed load.
namespace picture_passes {
std::atomic<uint64_t> g_frame{0};  // the present count of the frame to look at; 0 = none
std::atomic<uint64_t> g_area{0};   // of the drawable
std::mutex g_mtx;
std::vector<PicturePass> g_list MLR_GUARDED_BY(g_mtx);

inline bool on(uint64_t frame) {
    const uint64_t f = g_frame.load(std::memory_order_relaxed);
    return __builtin_expect(f != 0 && f == frame, 0);
}
// A quarter of the drawable's area counts too: a half-size pass is part of the chain.
void note(char kind, const std::string& name, uint64_t w, uint64_t h) {
    if (w * h * 4 < g_area.load(std::memory_order_relaxed)) return;
    std::lock_guard lock(g_mtx);
    if (!g_list.empty()) {
        PicturePass& last = g_list.back();
        if (last.kind == kind && last.name == name) {
            ++last.n;
            return;
        }
    }
    if (g_list.size() < 160) g_list.push_back({name, kind, static_cast<uint32_t>(w), static_cast<uint32_t>(h), 1});
}
}  // namespace picture_passes
