// The startup trace (runtime/core/startup_trace.hpp) without a game: what a line looks like, that a step, a missing name
// and the end are written as often as they should be, and the small judgements behind the watch thread's lines. Built by
// run_hitman_profile_test.py. The lines are checked against the pattern the launcher's reader uses.

#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <regex>
#include <string>
#include <thread>
#include <vector>

#include "core/boot_phase.hpp"
#include "core/logger.hpp"
#include "core/startup_trace.hpp"

static std::vector<std::string> g_lines;  // as the logger would write them
static std::mutex g_mtx;

namespace machlator {
void log_msg(LogLevel level, const char* tag, const char* fmt, ...) {
    char text[4096], line[4200];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    std::snprintf(line, sizeof(line), "[2026-12-24 01:02:03.004] [%c/%s] %s", "DIWE"[static_cast<int>(level)], tag, text);
    std::lock_guard lock(g_mtx);
    g_lines.push_back(line);
}
}  // namespace machlator

using namespace machlator;
using trace::Missing;
using trace::Step;

static int g_failed = 0;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            std::printf("FAIL line %d: %s\n", __LINE__, #c); \
            ++g_failed; \
        } \
    } while (0)

static int count(const std::string& part) {
    int n = 0;
    for (const std::string& l : g_lines) n += l.find(part) != std::string::npos;
    return n;
}
static void fresh(bool on = true) {
    trace::detail::reset_for_test();
    g_lines.clear();
    if (on) trace::enable("MLR_HITMAN");
}
static bool launcher_reads(const std::string& l) {
    static const std::regex re(R"(^\[[0-9:. -]{23}\] \[[IWE]/MLR_HITMAN\] FKH3 (stage=.{1,256})$)");
    return l.size() <= 320 && std::regex_match(l, re);
}
static bool all_readable() {
    for (const std::string& l : g_lines) {
        if (!launcher_reads(l)) {
            std::printf("  not readable: %s\n", l.c_str());
            return false;
        }
    }
    return true;
}

static void test_off() {
    fresh(false);
    trace::line(LogLevel::Info, "stage=x");
    trace::step(Step::kMain);
    trace::missing(Missing::kCall, "/usr/lib/a.dylib", "_f");
    trace::missing_summary("x");
    trace::end("exit", "code=%d", 0);
    char out[400];
    CHECK(trace::end_from_signal(out, sizeof(out), true, "crash", 11, 1, "x") == 0);
    CHECK(g_lines.empty() && !trace::on() && !trace::reached(Step::kMain) && trace::missing_count(Missing::kCall) == 0);
    CHECK(trace::since_enable_ms() == 0);
}

static void test_lines() {
    fresh();
    trace::line(LogLevel::Warn, "stage=a text=%s", "one\ntwo\x01\xed\x95\x9c");
    CHECK(g_lines.size() == 1 && g_lines[0] == "[2026-12-24 01:02:03.004] [W/MLR_HITMAN] FKH3 stage=a text=one_two____");
    trace::line(LogLevel::Info, "stage=long v=%s", std::string(2000, 'x').c_str());
    CHECK(g_lines[1].size() == std::string("[2026-12-24 01:02:03.004] [I/MLR_HITMAN] FKH3 ").size() + trace::kMaxText);
    trace::enable("OTHER");  // a second call changes nothing
    trace::line(LogLevel::Info, "stage=b");
    CHECK(count("[I/MLR_HITMAN] FKH3 stage=b") == 1 && count("OTHER") == 0);
    CHECK(all_readable());

    CHECK(trace::token("") == "none" && trace::token("a b=c\n\"%\xff") == "a_b_c____");
    CHECK(trace::token(std::string("a\0b", 3)) == "a_b");
    CHECK(trace::token("/System/Library/X", 9) == "Library/X" && trace::token("abcdef", 3, true) == "abc");
    CHECK(trace::token("-[NSObject(X) foo:$_*@/+.]").find('_') == 13);  // only the space changed

    // The limit, and the end after it.
    fresh();
    for (int i = 0; i < 3000; ++i) trace::line(LogLevel::Info, "stage=n i=%d", i);
    CHECK(g_lines.size() == trace::kMaxLines + 1 && count("stage=trace status=full") == 1);
    trace::end("exit", "code=%d", 3);
    CHECK(g_lines.size() == trace::kMaxLines + 2 && count("stage=end status=exit ms=") == 1 && count(" code=3") == 1);
}

static void test_steps() {
    fresh();
    std::vector<std::thread> ts;
    for (int t = 0; t < 8; ++t) {
        ts.emplace_back([] {
            for (int k = 0; k < 500; ++k) {
                for (int s = 0; s < static_cast<int>(Step::kCount); ++s) trace::step(static_cast<Step>(s));
            }
        });
    }
    for (auto& t : ts) t.join();
    CHECK(g_lines.size() == static_cast<size_t>(Step::kCount) && count("status=ok") == static_cast<int>(Step::kCount));
    CHECK(count("stage=first_frame step=present") == 1 && count("stage=steam step=client_loaded") == 1);
    CHECK(count("unknown") == 0 && trace::reached(Step::kPresent) && all_readable());
}

static void test_missing() {
    fresh();
    // Imports are only counted, by library.
    for (int i = 0; i < 5; ++i) trace::missing(Missing::kImport, "/System/Library/Frameworks/A.framework/Versions/A/A", "");
    for (int i = 0; i < 3; ++i) trace::missing(Missing::kImport, "/System/iOSSupport/System/Library/Frameworks/UIKit.framework/UIKit", "");
    CHECK(g_lines.empty() && trace::missing_count(Missing::kImport) == 8 && trace::uikit_count() == 3);
    trace::missing(Missing::kPlaceholder, "UIKit", "_OBJC_CLASS_$_UIView");  // an import of UIKit too: counted there
    trace::missing(Missing::kClass, {}, "UIApplication");
    trace::missing(Missing::kClass, {}, "UInt8Thing");
    trace::missing(Missing::kClass, {}, "GCThing");
    CHECK(trace::uikit_count() == 4);
    trace::missing(Missing::kCall, "/usr/lib/libz.1.dylib", "_inflate");
    trace::missing(Missing::kSelector, "NSWindow", "-foo:bar:");
    CHECK(count("kind=call owner=libz.1.dylib name=_inflate n=1 ") == 1);
    CHECK(count("kind=selector owner=NSWindow name=-foo:bar: n=1 ") == 1);
    CHECK(count("kind=class owner=none name=UIApplication n=1 ") == 1);
    trace::missing_summary("main");
    CHECK(count("status=summary at=main imports=8 calls=1 placeholder_classes=1 classes=3 selectors=1 dlsym=0 libraries=0 uikit=4") == 1);
    CHECK(count("status=imports_by_library libraries=2 top=A:5,UIKit:3") == 1);
    // Which pieces of UIKit the files refer to, whole names only.
    CHECK(count("stage=missing check=uikit_references UIApplicationMain=0 UIApplication=1 UIWindow=0 UIView=1 "
                "UIViewController=0 UIScreen=0 CADisplayLink=0") == 1);
    const size_t n = g_lines.size();
    trace::missing_summary("later");  // nothing new
    CHECK(g_lines.size() == n);
    trace::missing(Missing::kDlsym, "any", "x");
    trace::missing_summary("later");
    CHECK(count("status=summary at=later") == 1 && count("check=uikit_references") == 1);  // nothing new of UIKit
    trace::missing(Missing::kImport, "UIKit", "_UIApplicationMain");
    trace::missing(Missing::kImport, "QuartzCore", "_OBJC_CLASS_$_CADisplayLink");
    trace::missing_summary("again");
    CHECK(count("UIApplicationMain=1 UIApplication=1") == 1 && count("CADisplayLink=1") == 1);

    // A flood of one kind leaves room for the others.
    fresh();
    for (int i = 0; i < 500; ++i) trace::missing(Missing::kSelector, std::string(300, 'C'), std::string(300, 's'));
    trace::missing(Missing::kCall, "l", "_f");
    CHECK(count("kind=selector") == static_cast<int>(trace::kNamedPerKind) && count("kind=call") == 1);
    CHECK(trace::missing_count(Missing::kSelector) == 500 && all_readable());
    // Many libraries with long names: one line, still readable.
    for (int i = 0; i < 40; ++i) trace::missing(Missing::kImport, std::string(200, 'L') + std::to_string(i), "");
    trace::missing_summary("x");
    CHECK(count("libraries=40") == 1 && all_readable());
}

static void test_judgements() {
    using boot::Phase;
    CHECK(std::string(trace::fallback_class("")) == "unknown");
    CHECK(std::string(trace::fallback_class("MSL: something")) == "msl_source");
    CHECK(std::string(trace::fallback_class("Unsupported shader stage 7")) == "shader_stage");
    CHECK(std::string(trace::fallback_class("unhandled call air.foo.v4f32")) == "builtin");
    CHECK(std::string(trace::fallback_class("quite new")) == "other");
    CHECK(std::string(trace::fallback_class("Unsupported call llvm.sadd.sat.v2i32 (argc=2)")) == "builtin");
    CHECK(trace::fallback_what("Unsupported call llvm.sadd.sat.v2i32 (argc=2)") == "llvm.sadd.sat.v2i32");
    CHECK(trace::fallback_what("unhandled call air.foo.v4f32") == "air.foo.v4f32");
    CHECK(trace::fallback_what("Unsupported call Secret.air.name (argc=1)") == "none");  // a function of the game's
    CHECK(trace::fallback_what("Unsupported BINOP 13") == "binop_13");
    CHECK(trace::fallback_what("Unsupported compare predicate 40 on i1 operands") == "compare_40");
    CHECK(trace::fallback_what("Unsupported constant expression (record 12)") == "constexpr_12");
    CHECK(trace::fallback_what("Unsupported truncation to i1 (source 2 x 128 bits)") == "cast");
    CHECK(trace::fallback_what("quite new") == "none" && trace::fallback_what("") == "none");
    CHECK(trace::fallback_what("call llvm." + std::string(300, 'a')).size() <= 48);

    const auto block = [](auto set) {
        trace::FrameFacts f;
        f.phase = static_cast<int>(Phase::kGameEntered);
        f.metal_device = true;
        set(f);
        return std::string(trace::first_frame_block(f));
    };
    CHECK(block([](auto& f) { f.phase = static_cast<int>(Phase::kRunningInitializers); }) == "static_initializers");
    CHECK(block([](auto& f) { f.phase = static_cast<int>(Phase::kLoadingImage); }) == "loading_images");
    CHECK(block([](auto& f) { f.phase = static_cast<int>(Phase::kImagesLoaded); f.startup_stage = 1; }) == "pipeline_warm_up");
    CHECK(block([](auto& f) { f.metal_device = false; }) == "no_metal_device_asked");
    CHECK(block([](auto& f) { f.metal_device = false; f.surface_lost = true; }) == "no_surface");
    CHECK(block([](auto&) {}) == "no_gpu_work");
    CHECK(block([](auto& f) { f.compiling = true; }) == "compiling_pipeline");
    CHECK(block([](auto& f) { f.submitted = 4; }) == "gpu_finished_nothing");
    CHECK(block([](auto& f) { f.submitted = f.completed = 4; }) == "no_drawable_asked");
    CHECK(block([](auto& f) { f.submitted = f.completed = 4; f.drawables = f.drawables_failed = 2; }) == "no_drawable_given");
    CHECK(block([](auto& f) { f.submitted = f.completed = 4; f.drawables = 2; }) == "drawable_not_presented");
    CHECK(block([](auto& f) { f.device_lost = true; }) == "gpu_device_lost");
    CHECK(block([](auto& f) { f.presents = 1; f.device_lost = true; }) == "none");

    const auto dark = [](trace::PictureFacts p) { return std::string(trace::dark_picture_hint(p)); };
    CHECK(dark({}) == "not_sampled");
    CHECK(dark({.sampled = 9, .dark = 8}) == "none");
    CHECK(dark({.sampled = 9, .dark = 9, .never_rendered = 9, .draws = 5}) == "presented_without_rendering");
    CHECK(dark({.sampled = 9, .dark = 9}) == "no_draws");
    CHECK(dark({.sampled = 9, .dark = 9, .draws = 5, .pipelines_pending = 9}) == "pipelines_not_ready");
    CHECK(dark({.sampled = 9, .dark = 9, .draws = 5, .fragment_stubs = 1}) == "stub_shaders_in_use");
    CHECK(dark({.sampled = 9, .dark = 9, .draws = 5}) == "drawn_but_dark");

    // The part both numbers may contain is taken off once at most, and never more than there is.
    const auto m = trace::memory_bounds(3000, 500, 4000, 1500);
    CHECK(m.at_most == 7500 && m.at_least == 6000);
    const auto small = trace::memory_bounds(100, 0, 4000, 4000);
    CHECK(small.at_most == 4100 && small.at_least == 4000);
    const auto odd = trace::memory_bounds(3000, 0, 1000, 5000);
    CHECK(odd.at_most == 4000 && odd.at_least == 3000);
}

static void test_end() {
    fresh();
    trace::end("exit", "code=%d", 1);
    trace::end("exit", "code=%d", 2);
    char out[400];
    CHECK(trace::end_from_signal(out, sizeof(out), true, "crash", 11, 1, "x") == 0);
    CHECK(count("stage=end") == 1 && count("code=1") == 1 && all_readable());

    fresh();
    size_t n = trace::end_from_signal(out, sizeof(out), true, "crash", 11, 2, "phase 7 (in main) \x01 lib\nx");
    CHECK(n > 0 && out[n - 1] == '\n' && out[n] == '\0');
    std::string l(out, n - 1);
    CHECK(launcher_reads(l) && l.find("stage=end status=crash ms=") != std::string::npos);
    CHECK(l.find(" signal=11 code=2 at=phase_7_(in_main)___lib_x") != std::string::npos);
    // The same local time as the logger's.
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    char day[32];
    std::strftime(day, sizeof(day), "[%Y-%m-%d %H:", &tm);
    CHECK(l.rfind(day, 0) == 0);
    trace::end("exit", "code=%d", 1);
    CHECK(g_lines.empty());

    // A signal the game takes is not the end, and a loop of them does not fill the log.
    fresh();
    int written = 0;
    for (int i = 0; i < 100; ++i) written += trace::end_from_signal(out, sizeof(out), false, "taken_by_game", 11, 1, "x") != 0;
    CHECK(written == static_cast<int>(trace::kMaxSignals) && std::string(out).find("stage=signal") != std::string::npos);
    trace::end("exit", "code=%d", 0);
    CHECK(count("stage=end status=exit") == 1);
    fresh();
    n = trace::end_from_signal(out, sizeof(out), true, "crash", 6, 0, std::string(500, 'p').c_str());
    CHECK(launcher_reads(std::string(out, n - 1)));
    char tiny[40];
    fresh();
    n = trace::end_from_signal(tiny, sizeof(tiny), true, "crash", 6, 0, "x");
    CHECK(n == sizeof(tiny) - 1 && tiny[n] == '\0' && tiny[n - 1] == '\n');

    // Calendar: compared with the C library over 140 years, both sides of 1970 and of leap days.
    for (int64_t t = -2208988800 / 2; t < 3500000000; t += 86400 * 13 + 3607) {
        char raw[128], want[40];
        CHECK(trace::detail::format_raw_line(raw, sizeof(raw), "T", "stage=x", t * 1000 + 7, 0) > 0);
        const std::time_t tt = t;
        std::tm g{};
        gmtime_r(&tt, &g);
        std::strftime(want, sizeof(want), "[%Y-%m-%d %H:%M:%S.007]", &g);
        if (std::string(raw).rfind(want, 0) != 0) {
            CHECK(!"calendar");
            std::printf("  %s vs %s\n", raw, want);
            break;
        }
    }
}

// Lines that come back every half minute have a budget of their own: hours of them leave the steps' lines alone.
static void test_periodic() {
    fresh();
    for (uint32_t i = 0; i < trace::kMaxPeriodicLines + 50; ++i) trace::periodic(LogLevel::Info, "stage=performance check=frame fps=30.0");
    CHECK(count("check=frame") == static_cast<int>(trace::kMaxPeriodicLines));
    CHECK(count("reason=periodic_line_limit") == 1);
    trace::line(LogLevel::Info, "stage=surface status=ok");
    CHECK(count("stage=surface status=ok") == 1);
    CHECK(all_readable());
}

int main() {
    test_off();
    test_periodic();
    test_lines();
    test_steps();
    test_missing();
    test_judgements();
    test_end();
    std::printf(g_failed ? "%d check(s) failed\n" : "startup trace test passed\n", g_failed);
    return g_failed ? 1 : 0;
}
