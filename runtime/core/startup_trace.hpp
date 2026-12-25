#pragma once

// The start of a game as short, fixed lines: "FKH3 stage=<where> ...key=value...", under the tag of the profile that
// asked for them. The runtime's own log says everything and takes a reader who knows it; these lines are for a program
// (the launcher's log view) and for the question a failed start leaves: how far did it come, and what was missing.
//
// Off unless a profile turns it on (enable), so no other game gets a line or pays more than one relaxed load.
//
// The rules of a line, which the launcher's reader relies on:
//   - at most kMaxText bytes after "FKH3 ", printable ASCII only; names from the game go through token();
//   - a line states what happened, never what it means for the game: no line says that Steam accepted the player, that a
//     menu was reached or that a picture is right unless the thing named was measured;
//   - at most kMaxLines of them in a run (the end of the run is always written); what is measured again and again
//     (periodic) has a budget of its own, so a long run never crowds out the lines that say what went wrong.
//
// This file knows no other part of the runtime but the logger and the boot phase, so it is tested on a PC
// (tests/test_hitman). What reads the renderer and the process is game/startup_watch.cpp.
//
// step, line, missing and end go through a table that enable() sets, so a source file that calls them links without
// startup_trace.cpp (the PC tests build single files of the loader and the Darwin layer).

#include <atomic>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

#include "logger.hpp"

namespace machlator::trace {

inline constexpr size_t kMaxText = 256;   // after "FKH3 "
inline constexpr uint32_t kMaxLines = 900;
inline constexpr uint32_t kMaxPeriodicLines = 18000;
inline constexpr uint32_t kNamedPerKind = 48;  // missing(): this many names of a kind get a line, the rest are counted

enum class Step : uint8_t;
enum class Missing : uint8_t;
namespace detail {
struct Api {
    void (*step_first)(Step);
    void (*missing)(Missing, std::string_view owner, std::string_view name);
    void (*line)(LogLevel, const char* text);
    void (*end)(const char* status, const char* more);
    void (*periodic)(LogLevel, const char* text);
};
inline std::atomic<const Api*> g_api{nullptr};
}  // namespace detail
inline bool on() { return detail::g_api.load(std::memory_order_relaxed) != nullptr; }

// Turns the lines on for this process. `tag` is the log tag (a literal, kept). A second call changes nothing.
void enable(const char* tag);
int64_t since_enable_ms();

// One line: "FKH3 " + the formatted text, which starts with "stage=". Cut at kMaxText.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
inline void line(LogLevel level, const char* fmt, ...) {
    const detail::Api* const api = detail::g_api.load(std::memory_order_acquire);
    if (!api) return;
    char text[512];
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    if (n > 0) api->line(level, text);
}

// The same for a finished text that comes at intervals (stage=performance, stage=memory check=peak ...).
inline void periodic(LogLevel level, const char* text) {
    if (const detail::Api* const api = detail::g_api.load(std::memory_order_acquire)) api->periodic(level, text);
}

// `s` as one word of a line: what is not a letter, a digit or one of _.:+-/$*@()[] becomes '_'; at most `max` bytes, a
// longer one keeps its end (the end of a path tells more than its start) or, with `keep_start`, its start. "" becomes
// "none".
std::string token(std::string_view s, size_t max = 80, bool keep_start = false);

// --- Steps: the first time the start reaches a point ------------------------------------------------------------------
enum class Step : uint8_t {
    kVulkanDevice,   // the Vulkan device exists
    kImagesLoaded,
    kInitializers,   // all static initializers returned
    kMain,           // main() is about to be called
    kLaunched,       // the app delegate was told that launching finished
    kSteamClient,    // Valve's client library is loaded and answered the game's CreateInterface
    kMetalDevice,    // the game asked for the Metal device
    kDrawableSize,
    kShaderLibrary,
    kPipeline,
    kSubmit,         // first command buffer handed to the GPU
    kGpuDone,        // first command buffer the GPU finished
    kDrawable,       // first drawable given to the game
    kPresent,        // first vkQueuePresentKHR that the system took
    kCount,
};
struct StepName {
    const char* stage;
    const char* step;
};
StepName step_name(Step s);

namespace detail {
inline std::atomic<bool> g_step[static_cast<size_t>(Step::kCount)];
}
// Cheap enough for the render thread: after the first time two relaxed loads.
inline void step(Step s) {
    const detail::Api* const api = detail::g_api.load(std::memory_order_acquire);
    if (!api || detail::g_step[static_cast<size_t>(s)].load(std::memory_order_relaxed)) return;
    api->step_first(s);
}
inline bool reached(Step s) { return detail::g_step[static_cast<size_t>(s)].load(std::memory_order_relaxed); }

// --- What the game asked for and the runtime does not have ---------------------------------------------------------------
enum class Missing : uint8_t {
    kImport,       // a symbol an image binds; counted per library, no line of its own (most are never called)
    kCall,         // ... and the game called it: it returned 0
    kPlaceholder,  // a class an image refers to: an NSObject stand-in answers
    kClass,        // a class looked up by name: nil
    kSelector,     // a message nobody implements: 0
    kDlsym,        // dlsym gave null
    kLibrary,      // a library of the game is not on the disk
    kCount,
};
const char* missing_name(Missing m);

// Called once per distinct thing: the callers already leave out repeats. `owner` is the library or the class.
inline void missing(Missing what, std::string_view owner, std::string_view name) {
    if (const detail::Api* const api = detail::g_api.load(std::memory_order_acquire)) api->missing(what, owner, name);
}
uint32_t missing_count(Missing what);
// How many of the missing imports (classes among them) and of the classes looked up by name belong to UIKit: how much a
// Mac Catalyst program would need.
uint32_t uikit_count();
// The pieces of UIKit a Mac Catalyst program cannot start without, in the order it needs them, and which of them the game's
// files refer to although nobody provides them: bit i = kUikitParts[i].
inline constexpr const char* kUikitParts[] = {"UIApplicationMain", "UIApplication", "UIWindow", "UIView", "UIViewController",
                                              "UIScreen", "CADisplayLink"};
uint32_t uikit_parts();
// "stage=missing status=summary at=<at> ..." and the libraries with the most missing imports; nothing when no number
// changed since the last one.
void missing_summary(const char* at);

// --- Shaders that run as stubs --------------------------------------------------------------------------------------------
// The reason text of a failed AIR -> SPIR-V translation as one of a few classes.
const char* fallback_class(std::string_view reason);
// What of the shader language is missing, from the same reason, for the log to say at every repetition: the built-in function
// ("llvm.sadd.sat.v2i32", "air.foo.v4f32"), "binop_13", "unop_1", "compare_33", "constexpr_12", "record_45", "cast", or "none".
// A name of LLVM's or Metal's or one of those, 48 characters at most: never a name of the game's.
std::string fallback_what(std::string_view reason);

// --- Why there is no first frame yet ------------------------------------------------------------------------------------
struct FrameFacts {
    int phase = 0;           // boot::Phase
    int startup_stage = 0;   // gfx::metal::StartupStage: 1, 2 = the pipeline warm-up
    bool metal_device = false;
    bool surface_lost = false;
    bool compiling = false;  // a thread is inside vkCreate*Pipelines
    bool device_lost = false;
    uint64_t drawables = 0, drawables_failed = 0;
    uint64_t submitted = 0, completed = 0;
    uint64_t presents = 0;
};
// The first thing in the order of the start that has not happened, as one word.
const char* first_frame_block(const FrameFacts& f);

// The picture that was shown, from a few pixels of each presented image.
struct PictureFacts {
    uint64_t sampled = 0, dark = 0;       // images looked at; of them all pixels under the threshold
    uint64_t never_rendered = 0;          // presented although the game drew nothing into the drawable
    uint64_t draws = 0;                   // of the whole run
    uint64_t fragment_stubs = 0;          // fragment shaders that run as stubs
    uint64_t pipelines_pending = 0;       // draws left out because their pipeline was not ready
};
// Why every sampled image was dark, as one word: a pointer where to look, not a verdict.
const char* dark_picture_hint(const PictureFacts& p);

// --- Memory without counting anything twice --------------------------------------------------------------------------------
// The kernel's numbers of the process and the runtime's own GPU total overlap where a GPU buffer is mapped and touched by
// the CPU, by an amount neither of them says. So what the process holds is between two bounds, both of them given.
struct MemoryBounds {
    uint64_t at_least = 0, at_most = 0;
};
MemoryBounds memory_bounds(uint64_t rss, uint64_t swap, uint64_t gpu_total, uint64_t gpu_cpu_visible);

// --- The end of the run ---------------------------------------------------------------------------------------------------
// "stage=end ...": once, whatever comes first. Not from a signal handler.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 2, 3)))
#endif
inline void end(const char* status, const char* fmt, ...) {
    const detail::Api* const api = detail::g_api.load(std::memory_order_acquire);
    if (!api) return;
    char more[200] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(more, sizeof(more), fmt, args);
    va_end(args);
    api->end(status, more);
}
// The same from a signal handler: the finished log line (time stamp, tag, '\n') in `out`, 0 when the end was already
// written or the trace is off. No lock, no allocation, no time zone lookup. `final` false: a signal that a handler of the
// game takes, which may go on ("stage=signal", at most kMaxSignals of them).
inline constexpr uint32_t kMaxSignals = 12;
size_t end_from_signal(char* out, size_t cap, bool final, const char* status, int sig, int code, const char* phase);

namespace detail {
// "[YYYY-MM-DD HH:MM:SS.mmm] [E/<tag>] FKH3 <text>\n" as the logger writes it; `unix_ms` + `utc_offset_s` = local time.
size_t format_raw_line(char* out, size_t cap, const char* tag, const char* text, int64_t unix_ms, int64_t utc_offset_s);
void reset_for_test();
}

}  // namespace machlator::trace
