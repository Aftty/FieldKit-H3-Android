#include "startup_watch.hpp"

#include <dirent.h>
#include <pthread.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../core/boot_phase.hpp"
#include "../core/device_info.hpp"
#include "../core/startup_trace.hpp"
#include "../graphics/metal/metal_api.hpp"
#include "../graphics/metal/metal_shaders.hpp"
#include "../graphics/vulkan/device_report.hpp"
#include "../graphics/vulkan/idle_budget.hpp"
#include "../graphics/vulkan/vk_context.hpp"
#include "game_runner.hpp"
#include "memory_relief.hpp"
#include "perf_report.hpp"

extern "C" uint64_t darwin_reported_memory_override();  // darwin_sysctl_env.cpp: 0 = the device's RAM

namespace machlator::game {
namespace {

constexpr LogLevel kInfo = LogLevel::Info, kWarn = LogLevel::Warn;
using ull = unsigned long long;
ull mib(uint64_t bytes) { return static_cast<ull>(bytes >> 20); }

// The process as the kernel counts it, and what the whole phone has left. KiB in the files, bytes here.
struct ProcessMemory {
    bool has_swap = false;
    uint64_t rss = 0, anon = 0, file = 0, shmem = 0, swap = 0, peak = 0, available = 0, total = 0;
};
void read_fields(const char* path, std::initializer_list<std::pair<const char*, uint64_t*>> fields) {
    FILE* f = std::fopen(path, "re");
    if (!f) return;
    char buffer[4096];
    std::setvbuf(f, buffer, _IOFBF, sizeof(buffer));
    char line[256];
    while (std::fgets(line, sizeof(line), f)) {
        for (const auto& [name, out] : fields) {
            const size_t n = std::char_traits<char>::length(name);
            unsigned long long kib = 0;
            if (std::char_traits<char>::compare(line, name, n) == 0 && std::sscanf(line + n, ": %llu", &kib) == 1) {
                *out = static_cast<uint64_t>(kib) << 10;
            }
        }
    }
    std::fclose(f);
}
ProcessMemory process_memory() {
    ProcessMemory m;
    m.swap = UINT64_MAX;
    read_fields("/proc/self/status", {{"VmRSS", &m.rss}, {"RssAnon", &m.anon}, {"RssFile", &m.file}, {"RssShmem", &m.shmem},
                                      {"VmSwap", &m.swap}, {"VmHWM", &m.peak}});
    m.has_swap = m.swap != UINT64_MAX;
    if (!m.has_swap) m.swap = 0;
    m.available = UINT64_MAX;
    read_fields("/proc/meminfo", {{"MemAvailable", &m.available}, {"MemTotal", &m.total}});
    if (m.available > m.total) m.available = m.total = 0;  // incomplete /proc sample
    return m;
}

uint64_t process_cpu_ns() {
    timespec ts{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return 0;
    return static_cast<uint64_t>(ts.tv_sec) * 1'000'000'000 + static_cast<uint64_t>(ts.tv_nsec);
}

// Which thread used the most CPU time since the last look: /proc/self/task/<tid>/schedstat, whose first number is the time
// it ran. Once a window, not once a frame: some hundred small files.
class BusiestThread {
public:
    // "" when the kernel does not say or there was no look before.
    std::string look(double& pct) {
        pct = -1;
        std::unordered_map<int, uint64_t> now;
        const auto t = std::chrono::steady_clock::now();
        if (DIR* d = opendir("/proc/self/task")) {
            while (const dirent* e = readdir(d)) {
                const int tid = std::atoi(e->d_name);
                char path[64];
                std::snprintf(path, sizeof(path), "/proc/self/task/%d/schedstat", tid);
                unsigned long long ran = 0;
                if (tid <= 0 || !scan(path, "%llu", &ran)) continue;
                now.emplace(tid, ran);
            }
            closedir(d);
        }
        int busiest = 0;
        uint64_t most = 0;
        for (const auto& [tid, ran] : now) {
            const auto it = before_.find(tid);
            const uint64_t had = it == before_.end() ? 0 : it->second;
            if (ran > had && ran - had > most) most = ran - had, busiest = tid;
        }
        const double secs = std::chrono::duration<double>(t - at_).count();
        const bool first = before_.empty();
        before_.swap(now);
        at_ = t;
        if (first || busiest == 0 || secs <= 0) return {};
        pct = static_cast<double>(most) / 1e7 / secs;
        char path[64], name[32] = {};
        std::snprintf(path, sizeof(path), "/proc/self/task/%d/comm", busiest);
        return scan(path, "%31[^\n]", name) ? trace::token(name, 24) : "ended";
    }

private:
    template <typename T>
    static bool scan(const char* path, const char* fmt, T* out) {
        FILE* f = std::fopen(path, "re");
        if (!f) return false;
        char buffer[256];  // avoid a separate stdio buffer allocation for each task
        std::setvbuf(f, buffer, _IOFBF, sizeof(buffer));
        const int n = std::fscanf(f, fmt, out);
        std::fclose(f);
        return n == 1;
    }
    std::unordered_map<int, uint64_t> before_;
    std::chrono::steady_clock::time_point at_{};
};

// Seconds between two sets of stage=performance lines: MACHLATOR_PERF_LINES, 30 when it is not set, 0 = none.
double perf_line_secs() {
    const char* v = std::getenv("MACHLATOR_PERF_LINES");
    if (!v || !*v) return 30;
    const double s = std::strtod(v, nullptr);
    return s <= 0 ? 0 : std::clamp(s, 5.0, 600.0);
}

// On the heap and never freed: the app may end through exit(), which destroys statics under a running thread.
struct Control {
    std::mutex mtx;
    std::condition_variable cv;
    bool stop = false;  // mtx
    std::thread thread;
};
Control* g_control = nullptr;  // the game's main thread only (start, stop)

class Watch {
public:
    void run(Control& control) {
        const auto t0 = std::chrono::steady_clock::now();
        for (;;) {
            {
                std::unique_lock lock(control.mtx);
                if (control.cv.wait_for(lock, std::chrono::milliseconds(250), [&] { return control.stop; })) return;
            }
            secs_ = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            gfx::metal::get_render_start_facts(now_);
            first_frame();
            picture();
            frames();
            performance();
            if (secs_ >= next_shaders_) {
                shaders();
                shader_fallbacks();
                next_shaders_ = secs_ + 5.0;
            }
            if (secs_ >= next_relief_ || secs_ >= next_memory_) {
                // The 1 s pressure check and 5 s report often fall on the same tick.
                gfx::metal::MetalMemoryFacts g;
                gfx::metal::get_metal_memory_facts(g);
                const ProcessMemory p = process_memory();
                if (secs_ >= next_relief_) {
                    watch_memory(p, g);
                    next_relief_ = secs_ + 1.0;
                }
                if (secs_ >= next_memory_) {
                    memory(p, g);
                    next_memory_ = secs_ + 5.0;
                }
            }
        }
    }

private:
    // --- Until the first frame ---
    void first_frame() {
        if (now_.presents > 0) {
            if (first_present_ < 0) {
                first_present_ = secs_;
                last_present_change_ = secs_;
                memory_wanted_ = "first_frame";
                trace::missing_summary("first_frame");
            }
            return;
        }
        static constexpr double kAt[] = {10, 20, 30, 60, 120, 180, 300, 600};
        if (waits_ >= std::size(kAt) || secs_ < kAt[waits_]) return;
        while (waits_ < std::size(kAt) && secs_ >= kAt[waits_]) ++waits_;
        int startup_stage = 0;
        uint32_t done = 0, total = 0;
        gfx::metal::get_startup_progress(startup_stage, done, total);
        trace::FrameFacts f;
        f.phase = boot::g_phase.load(std::memory_order_acquire);
        f.startup_stage = startup_stage;
        f.metal_device = trace::reached(trace::Step::kMetalDevice);
        f.surface_lost = now_.surface_lost;
        f.compiling = now_.compiling_pipeline;
        f.device_lost = now_.device_lost;
        f.drawables = now_.drawables;
        f.drawables_failed = now_.drawables_failed;
        f.submitted = now_.submitted;
        f.completed = now_.completed;
        f.presents = now_.presents;
        char where[192];
        trace::line(kWarn, "stage=first_frame status=waiting secs=%.0f block=%s drawables=%llu drawables_failed=%llu "
                    "submitted=%llu completed=%llu pipelines=%llu draws=%llu at=%s", secs_, trace::first_frame_block(f),
                    static_cast<ull>(f.drawables), static_cast<ull>(f.drawables_failed), static_cast<ull>(f.submitted),
                    static_cast<ull>(f.completed), static_cast<ull>(now_.pipelines), static_cast<ull>(now_.draws),
                    trace::token(boot::describe(where, sizeof(where)), 64, true).c_str());
        trace::missing_summary("waiting");
    }

    // --- Dark or not ---
    void picture() {
        if (first_present_ < 0 || picture_lines_ >= 16) return;
        if (now_.first_lit_picture != 0 && !lit_said_) {
            lit_said_ = true;
            dark_said_ = false;
            ++picture_lines_;
            trace::line(kInfo, "stage=picture status=lit frame=%llu secs=%.1f dark_before=%llu",
                        static_cast<ull>(now_.first_lit_picture), secs_, static_cast<ull>(now_.dark_pictures));
            return;
        }
        if (now_.pictures == 0) {
            if (!dark_said_ && secs_ - first_present_ > 15) {
                dark_said_ = true;
                ++picture_lines_;
                trace::line(kWarn, "stage=picture status=not_sampled reason=swapchain_cannot_be_read presents=%llu",
                            static_cast<ull>(now_.presents));
            }
            return;
        }
        // At first every picture is looked at, after a lit one each 60th: ten of those are 10 s at 60 a second.
        const bool dark = lit_said_ ? now_.dark_run >= 10 : secs_ - first_present_ > 10 && now_.dark_run >= 10;
        if (dark && !dark_said_) {
            dark_said_ = true;
            ++picture_lines_;
            gfx::metal::ShaderTranslationStats st;
            gfx::metal::get_shader_translation_stats(st, 0);
            trace::PictureFacts p;
            p.sampled = lit_said_ ? now_.dark_run : now_.pictures;
            p.dark = lit_said_ ? now_.dark_run : now_.dark_pictures;
            p.never_rendered = lit_said_ ? 0 : now_.never_rendered;
            p.draws = now_.draws;
            p.fragment_stubs = st.fallback[1];
            p.pipelines_pending = now_.draws_skipped;
            trace::line(kWarn, "stage=picture status=%s hint=%s sampled=%llu never_rendered=%llu draws=%llu "
                        "drawable_draws=%llu dispatches=%llu draws_skipped=%llu fragment_stubs=%llu secs=%.0f",
                        lit_said_ ? "dark_again" : "dark", trace::dark_picture_hint(p), static_cast<ull>(p.sampled),
                        static_cast<ull>(now_.never_rendered), static_cast<ull>(now_.draws),
                        static_cast<ull>(now_.drawable_draws), static_cast<ull>(now_.dispatches),
                        static_cast<ull>(now_.draws_skipped), static_cast<ull>(p.fragment_stubs), secs_);
        } else if (lit_said_ && dark_said_ && now_.dark_run == 0) {
            dark_said_ = false;
            ++picture_lines_;
            trace::line(kInfo, "stage=picture status=lit_again frame=%llu secs=%.0f", static_cast<ull>(now_.presents), secs_);
        }
    }

    // --- Frames that stop coming ---
    void frames() {
        if (first_present_ < 0) return;
        if (now_.presents != presents_) {
            if (stalled_) {
                trace::line(kInfo, "stage=frames status=resumed after_secs=%.0f frame=%llu", secs_ - last_present_change_,
                            static_cast<ull>(now_.presents));
                stalled_ = false;
            }
            presents_ = now_.presents;
            last_present_change_ = secs_;
        } else if (!stalled_ && stalls_ < 12 && secs_ - last_present_change_ >= 10 && !now_.surface_lost) {
            stalled_ = true;
            ++stalls_;
            trace::line(kWarn, "stage=frames status=stopped secs=10 frame=%llu compiling=%d submitted=%llu completed=%llu "
                        "gpu_errors=%llu", static_cast<ull>(presents_), now_.compiling_pipeline ? 1 : 0,
                        static_cast<ull>(now_.submitted), static_cast<ull>(now_.completed), static_cast<ull>(now_.gpu_errors));
        }
    }

    // --- Shaders ---
    void shaders() {
        gfx::metal::ShaderTranslationStats st;
        gfx::metal::get_shader_translation_stats(st, 64);
        // Each new reason once, with how many shaders have it at that moment; the totals follow in the next line.
        for (const auto& [reason, count] : st.top_reasons) {
            if (reasons_.size() >= 32) break;
            if (!reasons_.emplace(reason, count).second) continue;
            trace::line(kWarn, "stage=shaders status=stub class=%s count=%llu reason=%s", trace::fallback_class(reason),
                        static_cast<ull>(count), trace::token(reason, 140, true).c_str());
        }
        uint64_t ok = 0, stubs = 0;
        for (int i = 0; i < 4; ++i) ok += st.translated[i], stubs += st.fallback[i];
        // New stubs, failures or refused pipelines at once; a growing count of good ones once a minute.
        const uint64_t bad = stubs + st.failed + now_.pipelines_failed;
        if (ok + bad == 0 || (bad == shader_bad_ && (ok == shader_ok_ || secs_ < next_shader_line_))) return;
        if (shader_lines_ >= 90) return;
        ++shader_lines_;
        shader_ok_ = ok;
        shader_bad_ = bad;
        next_shader_line_ = secs_ + 60;
        trace::line(bad ? kWarn : kInfo, "stage=shaders status=count translated=%llu/%llu/%llu/%llu stubs=%llu/%llu/%llu/%llu "
                    "order=vs/fs/cs/other failed=%llu passthrough=%llu pipelines=%llu pipelines_failed=%llu draws_skipped=%llu",
                    static_cast<ull>(st.translated[0]), static_cast<ull>(st.translated[1]), static_cast<ull>(st.translated[2]),
                    static_cast<ull>(st.translated[3]), static_cast<ull>(st.fallback[0]), static_cast<ull>(st.fallback[1]),
                    static_cast<ull>(st.fallback[2]), static_cast<ull>(st.fallback[3]), static_cast<ull>(st.failed),
                    static_cast<ull>(st.passthrough), static_cast<ull>(now_.pipelines), static_cast<ull>(now_.pipelines_failed),
                    static_cast<ull>(now_.draws_skipped));
    }

    // Which function a stub stands for, whether the game uses it and how big its work is: a kernel that never runs harms no
    // picture, one that runs once a frame over the whole picture does. A line when it is met and one when it is first used.
    void shader_fallbacks() {
        const std::vector<gfx::metal::ShaderFallback> stubs = gfx::metal::get_shader_fallbacks();
        if (!stubs.empty()) {
            const std::vector<gfx::metal::ShaderStubUse> uses = gfx::metal::get_shader_stub_uses();
            for (const gfx::metal::ShaderFallback& s : stubs) {
                gfx::metal::ShaderStubUse u;
                for (const gfx::metal::ShaderStubUse& one : uses) {
                    if (one.hash == s.hash) u.uses += one.uses, u.w = std::max(u.w, one.w), u.h = std::max(u.h, one.h);
                }
                const char* kind = gfx::metal::shader_stage_tag(s.stage);
                StubSaid& said = stubs_said_[std::string(kind) + s.hash];
                if (said.lines > 0 && (said.used || u.uses == 0)) continue;
                ++said.lines;
                said.used = u.uses > 0;
                trace::line(kWarn, "stage=graphics check=shader_fallback kind=%s hash=%s used=%s uses=%llu size=%ux%u frame=%llu "
                            "source=%s class=%s what=%s", kind, s.hash.c_str(), said.used ? "yes" : "not_yet", static_cast<ull>(u.uses),
                            u.w, u.h, static_cast<ull>(now_.presents), s.cached ? "cache" : "translation",
                            trace::fallback_class(s.reason), trace::fallback_what(s.reason).c_str());
                if (said.lines > 1) continue;
                trace::line(kWarn, "stage=graphics check=shader_fallback_cause hash=%s name=%s reason=%s", s.hash.c_str(),
                            trace::token(s.name, 40).c_str(), trace::token(s.reason, 130, true).c_str());
            }
        }
        // What the translator could only approximate: such a shader runs, and its picture may be slightly wrong.
        min_lod_shaders_ = 0;
        for (const auto& [text, count] : gfx::metal::get_shader_warnings()) {
            const bool applied = text == gfx::metal::kMinLodApplied;
            if (applied || text.find(gfx::metal::kMinLodIgnored) != std::string::npos) min_lod_shaders_ += count;
            if (applied || warnings_said_.size() >= 24) continue;
            if (!warnings_said_.emplace(text, count).second) continue;
            trace::line(kWarn, "stage=graphics check=shader_warning shaders=%u text=%s", count,
                        trace::token(text, 150, true).c_str());
        }
    }

    // --- The phone runs out of memory ---
    void relief(uint64_t available, uint64_t total) {
        if (total == 0 || available > total) return;
        // What the last trim brought: the allocator frees on a thread of its own, so it is looked at a little later.
        if (relief_check_ > 0 && secs_ >= relief_check_) {
            relief_check_ = 0;
            gfx::metal::MetalMemoryFacts g;
            gfx::metal::get_metal_memory_facts(g);
            const uint64_t back = relief_gpu_ > g.device ? relief_gpu_ - g.device : 0;
            if (relief_lines_ < 40) {
                ++relief_lines_;
                trace::line(kInfo, "stage=memory check=eviction status=done gpu_less=%llu gpu=%llu available_before=%llu "
                            "available=%llu unit=MiB", mib(back), mib(g.device), mib(relief_available_), mib(available));
            }
        }
        const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                             std::chrono::steady_clock::now().time_since_epoch()).count();
        const MemoryRelief::Action a = relief_.step(available, total, now);
        // Do not gate the policy on the diagnostic line cap. Publish before releasing
        // idle staging, so the reserve worker cannot immediately refill on its next tick.
        if (a.say) {
            gfx::vk::idle_pressure.store(relief_.level(), std::memory_order_relaxed);
            memory_wanted_ = "pressure";
        }
        if (a.say && relief_lines_ < 40) {
            ++relief_lines_;
            trace::line(relief_.level() == darwin::MemoryPressure::kNormal ? kInfo : kWarn, "stage=memory check=pressure "
                        "status=%s available=%llu total=%llu unit=MiB", pressure_name(relief_.level()), mib(available), mib(total));
        }
        if (a.trim_level == 0) return;
        gfx::metal::MetalMemoryFacts g;
        gfx::metal::get_metal_memory_facts(g);
        relief_gpu_ = g.device;
        relief_available_ = available;
        relief_check_ = secs_ + 3.0;
        gfx::metal::on_memory_trim(a.trim_level);
        ++evictions_;
        if (perf_last_) ++perf_memory_.trims;
    }

    // --- Where the frames' time goes ---
    PerfSample perf_sample() {
        PerfSample s;
        gfx::metal::get_frame_perf_facts(s.f);
        gfx::metal::get_frame_times(s.game, s.shown);
        s.process_cpu_ns = process_cpu_ns();
        return s;
    }
    static void say(const std::vector<std::string>& lines) {
        for (const std::string& l : lines) trace::periodic(kInfo, l.c_str());
    }
    void performance() {
        if (first_present_ < 0 || perf_secs_ <= 0) return;
        if (!perf_last_) {  // the first seconds are loading, but the ten minutes start here
            PerfExtra x;
            x.top_thread = busiest_.look(x.top_thread_pct);
            gfx::metal::take_scene_size();
            gfx::metal::take_gpu_report();
            perf_last_ = std::make_unique<PerfSample>(perf_sample());
            for (LongSpan& l : long_) l.from = std::make_unique<PerfSample>(*perf_last_), l.next = secs_ + l.secs;
            next_perf_ = secs_ + perf_secs_;
            return;
        }
        // Aim near the end of this window. Asking at report time would label the previous
        // window's scene with this one's present count, and lose the first sample entirely.
        if (!pass_requested_ && secs_ + 1.0 >= next_perf_ && secs_ < next_perf_) {
            gfx::metal::ask_picture_passes();
            pass_requested_ = true;
        }
        if (secs_ < next_perf_) return;
        next_perf_ = secs_ + perf_secs_;
        auto now = std::make_unique<PerfSample>(perf_sample());
        PerfExtra x;
        x.top_thread = busiest_.look(x.top_thread_pct);
        x.memory = std::exchange(perf_memory_, WindowMemory{});
        x.scene = gfx::metal::take_scene_size();
        perf::GpuDetail detail;
        x.gpu = gfx::metal::take_gpu_report(&detail);
        char span[16];
        std::snprintf(span, sizeof(span), "%.0fs", perf_secs_);
        say(performance_lines(span, *perf_last_, *now, x, true));
        say(gpu_pass_lines(span, x.gpu));
        say(gpu_sample_lines(span, x.gpu));
        say(gpu_detail_lines(span, detail, x.gpu));
        say(gpu_compute_lines(span, detail, x.gpu));
        say(gpu_option_lines(span, gfx::metal::gpu_options()));
        graphics();
        pass_requested_ = false;
        for (LongSpan& l : long_) {
            if (secs_ < l.next) continue;
            say(performance_lines(l.name, *l.from, *now, PerfExtra{}, false));
            l.from = std::make_unique<PerfSample>(*now);
            l.next = secs_ + l.secs;
        }
        perf_last_ = std::move(now);
    }

    // --- What a grainy picture can come from, with the lines above ---
    void graphics() {
        char text[trace::kMaxText + 1];
        // Again and again: who reads the log may see only its beginning and its end, and a stub is often used first in a level.
        const std::vector<gfx::metal::ShaderStubUse> uses = gfx::metal::get_shader_stub_uses();
        size_t stubs = 0;
        for (const gfx::metal::ShaderFallback& s : gfx::metal::get_shader_fallbacks()) {
            if (++stubs > 4) break;
            gfx::metal::ShaderStubUse u;
            for (const gfx::metal::ShaderStubUse& one : uses) {
                if (one.hash == s.hash) u.uses += one.uses, u.w = std::max(u.w, one.w), u.h = std::max(u.h, one.h);
            }
            std::snprintf(text, sizeof(text), "stage=graphics check=shader_fallback kind=%s hash=%s used=%s uses=%llu size=%ux%u "
                          "frame=%llu source=%s class=%s what=%s", gfx::metal::shader_stage_tag(s.stage), s.hash.c_str(),
                          u.uses ? "yes" : "not_yet", static_cast<ull>(u.uses), u.w, u.h, static_cast<ull>(now_.presents),
                          s.cached ? "cache" : "translation", trace::fallback_class(s.reason),
                          trace::fallback_what(s.reason).c_str());
            trace::periodic(kWarn, text);
        }
        gfx::metal::TextureFill t;
        gfx::metal::get_texture_fill(t);
        std::snprintf(text, sizeof(text), "stage=graphics check=textures textures=%u complete=%u top_missing=%u other_missing=%u "
                      "empty=%u low_views=%u uploads_checked=%llu changed_on_gpu=%llu changed_before_commit=%llu copied_aside=%llu",
                      t.textures, t.complete, t.top_missing, t.other_missing, t.empty, t.low_views, static_cast<ull>(t.uploads_checked),
                      static_cast<ull>(t.changed_on_gpu), static_cast<ull>(t.changed_before_commit), static_cast<ull>(t.copied_aside));
        trace::periodic(kInfo, text);
        std::snprintf(text, sizeof(text), "stage=graphics check=sampling min_lod=%s min_lod_shaders=%u driver_min_lod=%d samplers=%u "
                      "biased=%u bias_low=%.2f bias_high=%.2f least_level=%u",
                      min_lod_shaders_ == 0 ? "not_used" : t.min_lod_on ? "applied" : "ignored", min_lod_shaders_,
                      t.min_lod_driver ? 1 : 0, t.samplers, t.samplers_biased, static_cast<double>(t.bias_low),
                      static_cast<double>(t.bias_high), t.samplers_least);
        trace::periodic(kInfo, text);
        // Repeat even unchanged samples. The Android reader only sees the head and tail of long logs.
        if (pass_requested_) {
            uint64_t frame = 0;
            const auto passes = gfx::metal::take_picture_passes(frame);
            if (!passes.empty()) say(pass_lines(passes, frame));
        }
    }

    // The highest and the lowest point between two lines, looked at once a second: a level load can take a gigabyte for a few
    // seconds, and the line of the minute would not show it.
    void watch_memory(const ProcessMemory& p, const gfx::metal::MetalMemoryFacts& g) {
        if (perf_last_) perf_memory_.add(p.total, p.available, p.rss, p.swap, p.has_swap);
        const trace::MemoryBounds held = trace::memory_bounds(p.rss, p.swap, g.device, g.cpu_visible);
        window_.gpu = std::max(window_.gpu, g.device);
        window_.images = std::max(window_.images, g.images);
        window_.buffers = std::max(window_.buffers, g.buffers);
        window_.unused = std::max(window_.unused, g.unused);
        window_.rss = std::max(window_.rss, p.rss);
        window_.swap = std::max(window_.swap, p.swap);
        window_.held = std::max(window_.held, held.at_most);
        if (p.available) window_.available_low = std::min(window_.available_low, p.available);
        run_gpu_ = std::max(run_gpu_, g.device);
        run_held_ = std::max(run_held_, held.at_most);
        const auto before = relief_.level();
        relief(p.available, p.total);
        // The process can be killed inside a loading burst, long before the
        // current 60s window closes. Use the same sample for trim and diagnosis.
        if (p.total && p.available <= p.total) {
            run_available_ = std::min(run_available_, p.available);
            if (secs_ >= next_residency_ || before != relief_.level()) {
                next_residency_ = secs_ + (relief_.level() == darwin::MemoryPressure::kCritical ? 1.0 : 5.0);
                char line[trace::kMaxText + 1];
                std::snprintf(line, sizeof(line), "stage=memory check=residency secs=%.0f gpu=%llu textures=%llu "
                              "pending_images=%llu capped_live=%llu omitted=%llu available=%llu run_gpu=%llu "
                              "run_held_max=%llu run_available_min=%llu unit=MiB",
                              secs_, mib(g.device), mib(g.textures), mib(g.pending_images), static_cast<ull>(g.capped_live),
                              mib(g.omitted_bytes), mib(p.available), mib(run_gpu_), mib(run_held_), mib(run_available_));
                trace::periodic(kInfo, line);
                // Same sample as residency, including bursts shorter than the 30s performance window.
                char text[trace::kMaxText + 1];
                std::snprintf(text, sizeof(text), "stage=memory check=texture_policy secs=%.0f side=%u fits=%llu limited=%llu "
                              "plain=%llu kind=%llu usage=%llu levels=%llu shape=%llu implicit=%llu to512=%llu to256=%llu unit=MiB",
                              secs_, g.texture_limit, mib(g.tex_fits), mib(g.tex_limited), mib(g.tex_plain), mib(g.tex_kind),
                              mib(g.tex_usage), mib(g.tex_levels), mib(g.tex_shape), static_cast<ull>(g.tex_implicit),
                              mib(g.tex_to512), mib(g.tex_to256));
                trace::periodic(kInfo, text);
                // Keep the evidence available even when render diagnostics are off or Android kills the process.
                std::snprintf(text, sizeof(text), "stage=memory check=texture_formats secs=%.0f rect=%llu rect_live=%llu "
                              "rect_first=%u plain_id=%u plain_largest=%llu unmapped_first=%u refused_pitch=%llu "
                              "refused_first=%u unit=MiB",
                              secs_, mib(g.tex_rect_bytes), static_cast<ull>(g.tex_rect_live), g.tex_rect_first,
                              g.tex_plain_id, mib(g.tex_plain_largest), g.tex_unmapped_first,
                              static_cast<ull>(g.tex_refused_pitch), g.tex_refused_first);
                trace::periodic(kInfo, text);
            }
        }
        if (first_present_ < 0) return;
        low_held_ = std::min(low_held_, held.at_most);
        low_gpu_ = std::min(low_gpu_, g.device);
        if (next_peak_ == 0) {
            next_peak_ = secs_ + 60;
            next_growth_ = secs_ + 600;
            return;
        }
        char text[trace::kMaxText + 1];
        if (secs_ >= next_peak_) {
            next_peak_ = secs_ + 60;
            std::snprintf(text, sizeof(text), "stage=memory check=peak span=60s gpu=%llu images=%llu buffers=%llu unused=%llu "
                          "rss=%llu swap=%llu held_max=%llu available_min=%s run_gpu=%llu run_held_max=%llu evictions=%u unit=MiB",
                          mib(window_.gpu), mib(window_.images), mib(window_.buffers), mib(window_.unused), mib(window_.rss),
                          mib(window_.swap), mib(window_.held),
                          window_.available_low == UINT64_MAX ? "unsupported" : std::to_string(mib(window_.available_low)).c_str(),
                          mib(run_gpu_), mib(run_held_), evictions_);
            trace::periodic(kInfo, text);
            window_ = {};
        }
        if (secs_ >= next_growth_) {
            next_growth_ = secs_ + 600;
            const GrowthWatch::Result h = held_growth_.add(low_held_), d = gpu_growth_.add(low_gpu_);
            const bool grows = h.every_time || d.every_time;
            std::snprintf(text, sizeof(text), "stage=memory check=growth span=10min status=%s held_low=%llu held_low_first=%llu "
                          "gpu_low=%llu gpu_low_first=%llu windows=%d unit=MiB",
                          !h.full ? "collecting" : grows ? "rises_every_window" : "steady", mib(h.last), mib(h.first), mib(d.last),
                          mib(d.first), GrowthWatch::kWindows);
            trace::periodic(grows ? kWarn : kInfo, text);
            low_held_ = low_gpu_ = UINT64_MAX;
        }
    }

    // --- Memory ---
    void memory(const ProcessMemory& p, const gfx::metal::MetalMemoryFacts& g) {
        const trace::MemoryBounds held = trace::memory_bounds(p.rss, p.swap, g.device, g.cpu_visible);
        const int phase = boot::g_phase.load(std::memory_order_acquire);
        const char* why = memory_wanted_;
        memory_wanted_ = nullptr;
        if (!why && phase != memory_phase_) why = "phase";
        if (!why && (held.at_most > said_held_ + (256ull << 20) || held.at_most + (256ull << 20) < said_held_)) why = "changed";
        if (!why && secs_ >= next_memory_line_) why = "minute";
        if (!why || memory_lines_ >= 110) return;
        ++memory_lines_;
        memory_phase_ = phase;
        said_held_ = held.at_most;
        next_memory_line_ = secs_ + 60;
        trace::line(kInfo, "stage=memory part=process why=%s secs=%.0f rss=%llu anon=%llu file=%llu shmem=%llu swap=%llu "
                    "peak=%llu gpu=%llu gpu_mapped=%llu held_min=%llu held_max=%llu available=%llu unit=MiB",
                    why, secs_, mib(p.rss), mib(p.anon), mib(p.file), mib(p.shmem), mib(p.swap), mib(p.peak), mib(g.device),
                    mib(g.cpu_visible), mib(held.at_least), mib(held.at_most), mib(p.available));
        trace::line(kInfo, "stage=memory part=gpu total=%llu buffers=%llu images=%llu heap_blocks=%llu unused=%llu "
                    "render_targets=%llu textures=%llu told_budget=%llu told_allocated=%llu unit=MiB",
                    mib(g.device), mib(g.buffers), mib(g.images), mib(g.heap_blocks), mib(g.unused), mib(g.render_targets),
                    mib(g.textures), mib(g.told_budget), mib(g.told_allocated));
        const auto budget = gfx::vk::current_idle_budget();
        trace::line(kInfo, "stage=memory check=budget status=%s staging=%llu staging_max=%llu kept=%llu kept_max=%llu "
                    "prefetch=%d render_targets=%llu textures=%llu side=%u capped=%llu holes=%llu unit=MiB",
                    pressure_name(relief_.level()), mib(g.idle_staging), mib(budget.staging), mib(g.idle_kept),
                    mib(budget.dedicated), budget.prefetch ? 1 : 0, mib(g.render_targets), mib(g.textures),
                    g.texture_limit, static_cast<ull>(g.capped_run), static_cast<ull>(g.cap_holes_run));
        trace::line(kInfo, "stage=memory part=heaps order=automatic/placement/sparse count=%llu/%llu/%llu declared=%llu/%llu/%llu "
                    "textures_inside=%d unit=MiB",
                    static_cast<ull>(g.heaps[0]), static_cast<ull>(g.heaps[1]), static_cast<ull>(g.heaps[2]),
                    mib(g.heap_declared[0]), mib(g.heap_declared[1]), mib(g.heap_declared[2]), g.heap_textures_inside ? 1 : 0);
        // Memory a Mac would not take a second time (each byte in one of the four), and what the game gave up in vain.
        trace::line(kInfo, "stage=memory part=extra heap_textures=%llu aliased=%llu no_copy=%llu no_copy_n=%llu "
                    "memoryless=%llu memoryless_n=%llu purgeable_calls=%llu purgeable=%llu unit=MiB",
                    mib(g.heap_textures_outside), mib(g.aliased), mib(g.no_copy), static_cast<ull>(g.no_copy_n),
                    mib(g.memoryless), static_cast<ull>(g.memoryless_n), static_cast<ull>(g.purgeable_calls),
                    mib(g.purgeable_bytes));
        if (first_present_ >= 0 && secs_ > frames_from_secs_) {
            if (frames_from_secs_ > 0) {
                trace::line(kInfo, "stage=frames status=running frame=%llu fps=%.1f over_secs=%.0f draws=%llu gpu_errors=%llu",
                            static_cast<ull>(now_.presents),
                            static_cast<double>(now_.presents - frames_from_) / (secs_ - frames_from_secs_),
                            secs_ - frames_from_secs_, static_cast<ull>(now_.draws), static_cast<ull>(now_.gpu_errors));
            }
            frames_from_ = now_.presents;
            frames_from_secs_ = secs_;
        }
    }

    double secs_ = 0;
    gfx::metal::RenderStartFacts now_;

    double first_present_ = -1;
    size_t waits_ = 0;

    bool lit_said_ = false, dark_said_ = false;
    int picture_lines_ = 0;

    uint64_t presents_ = 0;
    double last_present_change_ = 0;
    bool stalled_ = false;
    int stalls_ = 0;

    double next_shaders_ = 5, next_shader_line_ = 0;
    std::unordered_map<std::string, uint64_t> reasons_;
    uint64_t shader_ok_ = 0, shader_bad_ = 0;
    int shader_lines_ = 0;

    struct StubSaid {
        int lines = 0;
        bool used = false;
    };
    std::unordered_map<std::string, StubSaid> stubs_said_;
    std::unordered_map<std::string, uint32_t> warnings_said_;
    uint32_t min_lod_shaders_ = 0;
    bool pass_requested_ = false;

    MemoryRelief relief_;
    double next_relief_ = 1, relief_check_ = 0;
    uint64_t relief_gpu_ = 0, relief_available_ = 0;
    int relief_lines_ = 0;

    const double perf_secs_ = perf_line_secs();
    double next_perf_ = 0;
    std::unique_ptr<PerfSample> perf_last_;
    struct LongSpan {
        const char* name;
        double secs, next = 0;
        std::unique_ptr<PerfSample> from{};
    };
    LongSpan long_[2] = {{"10min", 600}, {"30min", 1800}};
    BusiestThread busiest_;
    WindowMemory perf_memory_;

    struct Highest {
        uint64_t gpu = 0, images = 0, buffers = 0, unused = 0, rss = 0, swap = 0, held = 0, available_low = UINT64_MAX;
    };
    Highest window_;
    uint64_t run_gpu_ = 0, run_held_ = 0, low_held_ = UINT64_MAX, low_gpu_ = UINT64_MAX;
    uint64_t run_available_ = UINT64_MAX;
    double next_residency_ = 0, next_peak_ = 0, next_growth_ = 0;
    GrowthWatch held_growth_, gpu_growth_;
    uint32_t evictions_ = 0;

    double next_memory_ = 1, next_memory_line_ = 0;
    const char* memory_wanted_ = "start";
    int memory_phase_ = -1;
    uint64_t said_held_ = 0;
    int memory_lines_ = 0;
    uint64_t frames_from_ = 0;
    double frames_from_secs_ = 0;
};

}  // namespace

void start_startup_watch(const RunnerConfig& cfg, const gfx::vk::VkContext& vk, const StartupSettings& settings) {
    if (!trace::on()) return;
    static std::once_flag once;
    std::call_once(once, [&] {
        trace::step(trace::Step::kVulkanDevice);
        gfx::vk::trace_device_report(vk);
        // What the Metal layer answers or lacks, from its code, so that a game's question can be read against it. The
        // GPU's own features are the driver_features line: a feature the runtime lacks is unsupported whatever that says.
        trace::line(kInfo, "stage=metal check=features argument_buffers=tier2 mesh_shaders=unsupported mtlio=unsupported "
                    "sparse_textures=unsupported function_pointers=unsupported raytracing=%s msaa=single_sampled",
                    vk.supports_ray_query() ? "ray_query" : "unsupported");
        trace::line(kInfo, "stage=metal check=memory_modes memoryless=ordinary_image purgeable=contents_kept no_copy=%s",
                    !settings.share_no_copy ? "copied" : vk.placed_maps() ? "shared" : "copied_driver_cannot_share");
        gfx::metal::RenderStartFacts r;
        gfx::metal::get_render_start_facts(r);
        const uint64_t ram = device::info().ram_bytes;
        const uint64_t told = darwin_reported_memory_override();
        trace::line(kInfo, "stage=config width=%u height=%u fps_limit=%u phone_ram_mib=%llu told_ram_mib=%llu low_memory=%d "
                    "heap_textures_inside=%d steam_client=%d", cfg.width, cfg.height, r.fps_limit, mib(ram),
                    mib(told ? told : ram), settings.low_memory ? 1 : 0,
                    (cfg.ab_flags & RunnerConfig::kExpHeapTextures) != 0 ? 1 : 0, settings.steam_client ? 1 : 0);
        if (settings.drm_free_refused) {
            trace::line(kWarn, "stage=steam check=offline_stand_in status=refused reason=profile_needs_steam");
        }
        if (!settings.steam_client) {
            trace::line(kWarn, "stage=steam check=client status=missing reason=launcher_named_no_client");
        }
        gfx::metal::watch_first_pictures(true);
        gfx::metal::collect_frame_perf(perf_line_secs() > 0);
        if (perf_line_secs() > 0) gfx::metal::follow_texture_fill();
        g_control = new Control;
        g_control->thread = std::thread([control = g_control] {
            pthread_setname_np(pthread_self(), "mlr-fkh3");
            Watch w;
            w.run(*control);
        });
    });
}

void stop_startup_watch() {
    if (!g_control || !g_control->thread.joinable()) return;
    {
        std::lock_guard lock(g_control->mtx);
        g_control->stop = true;
    }
    g_control->cv.notify_all();
    g_control->thread.join();
    gfx::vk::idle_pressure.store(darwin::MemoryPressure::kNormal, std::memory_order_relaxed);
}

}  // namespace machlator::game
