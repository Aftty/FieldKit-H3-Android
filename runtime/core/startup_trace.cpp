#include "startup_trace.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iterator>
#include <map>
#include <mutex>
#include <vector>

#include "boot_phase.hpp"

namespace machlator::trace {
namespace {

std::atomic<const char*> g_tag{"MLR_TRACE"};
std::atomic<int64_t> g_start_ms{0};
std::atomic<int64_t> g_utc_offset_s{0};
std::atomic<uint32_t> g_lines{0}, g_periodic{0};
std::atomic<bool> g_ended{false};
std::atomic<uint32_t> g_signals{0};

std::mutex g_missing_mtx;
std::atomic<uint32_t> g_missing[static_cast<size_t>(Missing::kCount)];
std::atomic<uint32_t> g_uikit{0};
std::atomic<uint32_t> g_uikit_parts{0};  // uikit_parts
uint32_t g_uikit_parts_said = 0;         // g_missing_mtx
std::map<std::string, uint32_t>& imports_by_library() {  // g_missing_mtx; never destroyed: threads outlive the statics
    static auto* m = new std::map<std::string, uint32_t>;
    return *m;
}
uint32_t g_summed = 0;  // g_missing_mtx: the total the last summary was written at

int64_t steady_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::string_view last_part(std::string_view path) {
    const size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

void emit(LogLevel level, const char* text) {
    char clean[kMaxText + 1];
    size_t n = 0;
    for (const char* p = text; *p && n < kMaxText; ++p) {
        const auto c = static_cast<unsigned char>(*p);
        clean[n++] = c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '_';
    }
    clean[n] = '\0';
    log_msg(level, g_tag.load(std::memory_order_relaxed), "FKH3 %s", clean);
}

bool take_line() {
    const uint32_t n = g_lines.fetch_add(1, std::memory_order_relaxed);
    if (n == kMaxLines) emit(LogLevel::Warn, "stage=trace status=full reason=line_limit");
    return n < kMaxLines;
}

bool is_uikit(std::string_view owner, std::string_view name) {
    if (last_part(owner) == "UIKit" || last_part(owner) == "UIKitCore") return true;
    if (name.rfind("_OBJC_CLASS_$_", 0) == 0) name.remove_prefix(14);
    // The class prefix: "UI" and a capital letter. Checked only for names without a library (a lookup by name).
    return owner.empty() && name.size() > 2 && name[0] == 'U' && name[1] == 'I' && name[2] >= 'A' && name[2] <= 'Z';
}

void write_line(LogLevel level, const char* text) {
    if (take_line()) emit(level, text);
}

void write_periodic(LogLevel level, const char* text) {
    const uint32_t n = g_periodic.fetch_add(1, std::memory_order_relaxed);
    if (n == kMaxPeriodicLines) emit(LogLevel::Warn, "stage=trace status=full reason=periodic_line_limit");
    if (n < kMaxPeriodicLines) emit(level, text);
}

void step_first(Step s) {
    if (detail::g_step[static_cast<size_t>(s)].exchange(true, std::memory_order_acq_rel)) return;
    const StepName n = step_name(s);
    line(LogLevel::Info, "stage=%s step=%s status=ok ms=%lld", n.stage, n.step, static_cast<long long>(since_enable_ms()));
}

void note_missing(Missing what, std::string_view owner, std::string_view name) {
    if (what >= Missing::kCount) return;
    // A missing class is an import and a placeholder: counted as the first.
    if ((what == Missing::kImport || what == Missing::kClass) && is_uikit(owner, name)) {
        g_uikit.fetch_add(1, std::memory_order_relaxed);
    }
    if (what == Missing::kImport || what == Missing::kClass || what == Missing::kPlaceholder) {
        std::string_view plain = name;
        if (plain.rfind("_OBJC_CLASS_$_", 0) == 0) plain.remove_prefix(14);
        else if (plain.rfind('_', 0) == 0) plain.remove_prefix(1);
        for (size_t i = 0; i < std::size(kUikitParts); ++i) {
            if (plain == kUikitParts[i]) g_uikit_parts.fetch_or(1u << i, std::memory_order_relaxed);
        }
    }
    if (what == Missing::kImport) {
        std::lock_guard lock(g_missing_mtx);
        ++imports_by_library()[std::string(last_part(owner))];
    }
    const uint32_t n = g_missing[static_cast<size_t>(what)].fetch_add(1, std::memory_order_relaxed);
    if (what == Missing::kImport || n >= kNamedPerKind) return;
    line(LogLevel::Warn, "stage=missing kind=%s owner=%s name=%s n=%u ms=%lld", missing_name(what),
         token(last_part(owner), 60).c_str(), token(name, 110).c_str(), n + 1,
         static_cast<long long>(since_enable_ms()));
}

void write_end(const char* status, const char* more) {
    if (g_ended.exchange(true, std::memory_order_acq_rel)) return;
    char text[320];
    std::snprintf(text, sizeof(text), "stage=end status=%s ms=%lld%s%s", status,
                  static_cast<long long>(since_enable_ms()), more[0] ? " " : "", more);
    emit(LogLevel::Info, text);  // not write_line(): the end is written whatever came before
}

}  // namespace

std::string token(std::string_view s, size_t max, bool keep_start) {
    if (s.empty() || max == 0) return "none";
    if (s.size() > max) s = keep_start ? s.substr(0, max) : s.substr(s.size() - max);
    std::string out(s);
    for (char& c : out) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (!plain && (c == '\0' || !std::strchr("_.:+-/$*@()[]", c))) c = '_';
    }
    return out;
}

StepName step_name(Step s) {
    switch (s) {
        case Step::kVulkanDevice: return {"vulkan", "device"};
        case Step::kImagesLoaded: return {"image", "loaded"};
        case Step::kInitializers: return {"initializers", "done"};
        case Step::kMain: return {"main", "entered"};
        case Step::kLaunched: return {"app", "launched"};
        case Step::kSteamClient: return {"steam", "client_loaded"};
        case Step::kMetalDevice: return {"metal", "device"};
        case Step::kDrawableSize: return {"metal", "layer_size"};
        case Step::kShaderLibrary: return {"metal", "shader_library"};
        case Step::kPipeline: return {"metal", "pipeline"};
        case Step::kSubmit: return {"metal", "submit"};
        case Step::kGpuDone: return {"metal", "gpu_done"};
        case Step::kDrawable: return {"metal", "drawable"};
        case Step::kPresent: return {"first_frame", "present"};
        case Step::kCount: break;
    }
    return {"unknown", "unknown"};
}

const char* missing_name(Missing m) {
    switch (m) {
        case Missing::kImport: return "import";
        case Missing::kCall: return "call";
        case Missing::kPlaceholder: return "placeholder_class";
        case Missing::kClass: return "class";
        case Missing::kSelector: return "selector";
        case Missing::kDlsym: return "dlsym";
        case Missing::kLibrary: return "library";
        case Missing::kCount: break;
    }
    return "unknown";
}

uint32_t missing_count(Missing what) {
    return what < Missing::kCount ? g_missing[static_cast<size_t>(what)].load(std::memory_order_relaxed) : 0;
}

uint32_t uikit_count() { return g_uikit.load(std::memory_order_relaxed); }
uint32_t uikit_parts() { return g_uikit_parts.load(std::memory_order_relaxed); }

void missing_summary(const char* at) {
    if (!on()) return;
    uint32_t total = 0;
    for (const auto& n : g_missing) total += n.load(std::memory_order_relaxed);
    std::vector<std::pair<std::string, uint32_t>> libs;
    const uint32_t parts = uikit_parts();
    bool new_parts = false;
    {
        std::lock_guard lock(g_missing_mtx);
        if (total == g_summed) return;
        g_summed = total;
        new_parts = parts != g_uikit_parts_said;
        g_uikit_parts_said = parts;
        libs.assign(imports_by_library().begin(), imports_by_library().end());
    }
    line(LogLevel::Info,
         "stage=missing status=summary at=%s imports=%u calls=%u placeholder_classes=%u classes=%u selectors=%u "
         "dlsym=%u libraries=%u uikit=%u",
         token(at ? at : "", 24).c_str(), missing_count(Missing::kImport), missing_count(Missing::kCall),
         missing_count(Missing::kPlaceholder), missing_count(Missing::kClass), missing_count(Missing::kSelector),
         missing_count(Missing::kDlsym), missing_count(Missing::kLibrary), uikit_count());
    if (new_parts) {
        std::string s;
        for (size_t i = 0; i < std::size(kUikitParts); ++i) {
            s += std::string(" ") + kUikitParts[i] + "=" + ((parts >> i) & 1u ? "1" : "0");
        }
        line(LogLevel::Warn, "stage=missing check=uikit_references%s", s.c_str());
    }
    if (libs.empty()) return;
    std::sort(libs.begin(), libs.end(),
              [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
    std::string top;
    for (size_t i = 0; i < libs.size() && i < 6; ++i) {
        top += (i ? "," : "") + token(libs[i].first, 26) + ":" + std::to_string(libs[i].second);
    }
    line(LogLevel::Info, "stage=missing status=imports_by_library libraries=%zu top=%s", libs.size(), top.c_str());
}

const char* fallback_class(std::string_view r) {
    const auto has = [r](std::string_view what) { return r.find(what) != std::string_view::npos; };
    // The first match counts: the more specific texts come first.
    if (r.empty()) return "unknown";
    if (has("blamed for GPU faults")) return "disabled_after_gpu_fault";
    if (r.rfind("MSL:", 0) == 0 || has("compiled from MSL source")) return "msl_source";
    if (has("ntersection function") || has("air.intersect") || has("ray tracing")) return "ray_tracing";
    if (has("Unsupported shader stage")) return "shader_stage";
    if (has("stage-in") || has("Stage-in")) return "stage_in";
    if (has("ontrol flow") || has("tructured CFG") || has("malformed br") || has("malformed switch") ||
        has("terminators") || has("outside the block range")) {
        return "control_flow";
    }
    if (has("linked function") || has("inlining") || has("tail-calls") || has("No entry function")) return "function_call";
    if (has("argument buffer")) return "argument_buffer";
    if (has("bitcode") || has("Bitcode") || has("bitstream") || has("MTLB") || has("ecord") || has("abbrev")) {
        return "bitcode_format";
    }
    if (has("texture") || has("sampler")) return "texture";
    if (has("atomic") || has("CMPXCHG")) return "atomic";
    if (has("air.") || has("llvm.")) return "builtin";  // "llvm." was "other" up to 2026-12-25
    if (has("before its definition")) return "value_order";
    if (has("copy") || has("alloca") || has("memory") || has("local") || has("memset") || has("memcpy")) return "memory_access";
    if (has("empty module")) return "empty_module";
    return "other";
}

std::string fallback_what(std::string_view r) {
    // A built-in function: as far as its name goes. Only as a word of its own, for a function of the game's may hold "air.".
    for (const std::string_view lead : {std::string_view("llvm."), std::string_view("air.")}) {
        for (size_t at = r.find(lead); at != std::string_view::npos; at = r.find(lead, at + 1)) {
            if (at > 0 && r[at - 1] != ' ' && r[at - 1] != '(') continue;
            size_t end = at;
            while (end < r.size() && end - at < 48 &&
                   ((r[end] >= 'a' && r[end] <= 'z') || (r[end] >= '0' && r[end] <= '9') || r[end] == '_' || r[end] == '.')) {
                ++end;
            }
            if (end - at > lead.size()) return std::string(r.substr(at, end - at));
        }
    }
    static constexpr struct { std::string_view text, code; } kCodes[] = {
        {"Unsupported BINOP ", "binop"}, {"Unsupported binary operator ", "binop"}, {"Unsupported unary opcode ", "unop"},
        {"Unsupported compare predicate ", "compare"}, {"Unsupported constant expression (record ", "constexpr"},
        {"Unsupported function record ", "record"}, {"Unsupported complex opcode rec=", "record"},
        {"value reference (rc=", "record"},
    };
    for (const auto& c : kCodes) {
        const size_t at = r.find(c.text);
        if (at == std::string_view::npos) continue;
        std::string out(c.code);
        out += '_';
        for (size_t i = at + c.text.size(); i < r.size() && r[i] >= '0' && r[i] <= '9' && out.size() < 24; ++i) out += r[i];
        return out;
    }
    if (r.find("onversion") != std::string_view::npos || r.find("truncation") != std::string_view::npos) return "cast";
    return "none";
}

const char* first_frame_block(const FrameFacts& f) {
    using boot::Phase;
    if (f.presents > 0) return "none";
    if (f.device_lost) return "gpu_device_lost";
    if (f.phase < static_cast<int>(Phase::kGameEntered)) {
        if (f.startup_stage == 1 || f.startup_stage == 2) return "pipeline_warm_up";
        switch (static_cast<Phase>(f.phase)) {
            case Phase::kLoadingImage: return "loading_images";
            case Phase::kRunningInitializers: return "static_initializers";
            case Phase::kImagesLoaded:
            case Phase::kInitializersDone: return "before_main";
            default: return "runtime_start";
        }
    }
    if (f.surface_lost) return "no_surface";
    if (!f.metal_device) return "no_metal_device_asked";
    if (f.drawables == 0 && f.submitted == 0) return f.compiling ? "compiling_pipeline" : "no_gpu_work";
    if (f.submitted > 0 && f.completed == 0) return "gpu_finished_nothing";
    if (f.drawables == 0) return f.compiling ? "compiling_pipeline" : "no_drawable_asked";
    if (f.drawables_failed >= f.drawables) return "no_drawable_given";
    return f.compiling ? "compiling_pipeline" : "drawable_not_presented";
}

const char* dark_picture_hint(const PictureFacts& p) {
    if (p.sampled == 0) return "not_sampled";
    if (p.dark < p.sampled) return "none";
    if (p.never_rendered >= p.sampled) return "presented_without_rendering";
    if (p.draws == 0) return "no_draws";
    if (p.pipelines_pending > 0 && p.pipelines_pending >= p.draws) return "pipelines_not_ready";
    if (p.fragment_stubs > 0) return "stub_shaders_in_use";
    return "drawn_but_dark";
}

MemoryBounds memory_bounds(uint64_t rss, uint64_t swap, uint64_t gpu_total, uint64_t gpu_cpu_visible) {
    const uint64_t cpu = rss + swap;
    const uint64_t overlap = std::min({gpu_cpu_visible, gpu_total, cpu});
    return {cpu + gpu_total - overlap, cpu + gpu_total};
}

void enable(const char* tag) {
    if (on()) return;
    if (tag && *tag) g_tag.store(tag, std::memory_order_relaxed);
    g_start_ms.store(steady_ms(), std::memory_order_relaxed);
    // The signal handler cannot ask for the time zone, so its offset is taken now.
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    if (localtime_r(&now, &local)) g_utc_offset_s.store(local.tm_gmtoff, std::memory_order_relaxed);
    static const detail::Api api{&step_first, &note_missing, &write_line, &write_end, &write_periodic};
    detail::g_api.store(&api, std::memory_order_release);
}

int64_t since_enable_ms() { return on() ? steady_ms() - g_start_ms.load(std::memory_order_relaxed) : 0; }

size_t detail::format_raw_line(char* out, size_t cap, const char* tag, const char* text, int64_t unix_ms,
                               int64_t utc_offset_s) {
    if (!out || cap < 2) return 0;
    const int64_t local_ms = unix_ms + utc_offset_s * 1000;
    int64_t secs = local_ms / 1000, ms = local_ms % 1000;
    if (ms < 0) ms += 1000, --secs;
    int64_t days = secs / 86400, sod = secs % 86400;
    if (sod < 0) sod += 86400, --days;
    // Days since 1970-01-01 to a civil date (Howard Hinnant's days_from_civil, the other way round).
    days += 719468;
    const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    const auto doe = static_cast<unsigned>(days - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned day = doy - (153 * mp + 2) / 5 + 1;
    const unsigned month = mp < 10 ? mp + 3 : mp - 9;
    const int year = static_cast<int>(static_cast<int64_t>(yoe) + era * 400 + (month <= 2 ? 1 : 0));
    char clean[kMaxText + 1];
    size_t n = 0;
    for (const char* p = text; p && *p && n < kMaxText; ++p) {
        const auto c = static_cast<unsigned char>(*p);
        clean[n++] = c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '_';
    }
    clean[n] = '\0';
    const int len = std::snprintf(out, cap, "[%04d-%02u-%02u %02d:%02d:%02d.%03d] [E/%s] FKH3 %s\n", year, month, day,
                                  static_cast<int>(sod / 3600), static_cast<int>(sod / 60 % 60),
                                  static_cast<int>(sod % 60), static_cast<int>(ms), tag, clean);
    if (len <= 0) return 0;
    if (static_cast<size_t>(len) < cap) return static_cast<size_t>(len);
    out[cap - 2] = '\n';
    return cap - 1;
}

size_t end_from_signal(char* out, size_t cap, bool final, const char* status, int sig, int code, const char* phase) {
    if (!on()) return 0;
    if (final ? g_ended.exchange(true, std::memory_order_acq_rel)
              : g_signals.fetch_add(1, std::memory_order_relaxed) >= kMaxSignals) {
        return 0;
    }
    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    timespec mono{};
    clock_gettime(CLOCK_MONOTONIC, &mono);  // steady_clock's clock
    const int64_t ran = static_cast<int64_t>(mono.tv_sec) * 1000 + mono.tv_nsec / 1000000 -
                        g_start_ms.load(std::memory_order_relaxed);
    char where[128];
    size_t n = 0;
    for (const char* p = phase ? phase : "unknown"; *p && n + 1 < sizeof(where); ++p) where[n++] = *p == ' ' ? '_' : *p;
    where[n] = '\0';
    char text[320];
    std::snprintf(text, sizeof(text), "stage=%s status=%s ms=%lld signal=%d code=%d at=%s", final ? "end" : "signal", status,
                  static_cast<long long>(ran), sig, code, where);
    return detail::format_raw_line(out, cap, g_tag.load(std::memory_order_relaxed), text,
                                   static_cast<int64_t>(now.tv_sec) * 1000 + now.tv_nsec / 1000000,
                                   g_utc_offset_s.load(std::memory_order_relaxed));
}

void detail::reset_for_test() {
    detail::g_api = nullptr;
    g_tag = "MLR_TRACE";
    g_lines = 0;
    g_periodic = 0;
    g_ended = false;
    g_signals = 0;
    g_uikit = 0;
    g_uikit_parts = 0;
    for (auto& s : detail::g_step) s = false;
    for (auto& m : g_missing) m = 0;
    std::lock_guard lock(g_missing_mtx);
    imports_by_library().clear();
    g_summed = 0;
    g_uikit_parts_said = 0;
}

}  // namespace machlator::trace
