// The places in the runtime that feed the startup trace, with real Mach-O files: a program for Mac Catalyst goes through
// the loader and HITMAN's profile, its missing library, dlopen and dlsym misses and version questions are looked at.
// Nothing of the programs runs. Built by run_trace_hooks_test.py.

#include <cstdarg>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

#include "core/logger.hpp"
#include "core/startup_trace.hpp"
#include "core/trampoline_pool.hpp"
#include "darwin/darwin_abi.hpp"
#include "game/game_profile.hpp"
#include "game/game_runner.hpp"
#include "loader/dyld_compat.hpp"
#include "loader/macho_mapper.hpp"
#include "loader/symbol_resolver.hpp"

static std::vector<std::string> g_lines;

namespace machlator {
void log_msg(LogLevel, const char* tag, const char* fmt, ...) {
    char text[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (std::string(tag) == "MLR_HITMAN") g_lines.push_back(text);
}
bool log_first_time(const char* key) {
    static std::set<std::string> seen;
    return seen.insert(key).second;
}
LogLevel min_log_level() { return LogLevel::Info; }
void flush_log() {}
namespace vfs {
bool ensure_file(const std::string&) { return true; }  // no network game here (runtime/vfs/net_vfs.cpp)
}
}  // namespace machlator

namespace machlator::darwin {
void init_darwin_sys_context(loader::DyldRuntime* dyld, const std::string& exe_path);
extern "C" void* darwin_dlopen(const char* path, int mode);
extern "C" void* darwin_dlsym(void* handle, const char* symbol);
extern "C" bool darwin_availability_version_check(uint32_t count, const void* versions);
}  // namespace machlator::darwin

using namespace machlator;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) \
    do { \
        ++g_checks; \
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

struct Version {
    uint32_t platform, version;
};
static bool has(std::vector<Version> v) {
    return darwin::darwin_availability_version_check(static_cast<uint32_t>(v.size()), v.data());
}
static constexpr uint32_t v(uint32_t major, uint32_t minor) { return major << 16 | minor << 8; }

int main(int argc, char** argv) {
    if (argc < 3) return 2;  // the Mac Catalyst program, the macOS program
    loader::SymbolResolver resolver;
    loader::DyldRuntime dyld(resolver);
    darwin::init_darwin_sys_context(&dyld, argv[2]);

    // Off: the same calls say nothing.
    CHECK(darwin::darwin_dlsym(reinterpret_cast<void*>(-2), "fkh3_not_there_0") == nullptr);
    CHECK(g_lines.empty());

    game::GameProfile* const p = game::find_profile("dk.ioi.ios.hitman");
    CHECK(p != nullptr);
    if (!p) return 1;
    p->prepare(game::RunnerConfig{});

    // A macOS program: an iOS question is not for it, as before.
    std::string err;
    loader::LoadedImage* const mac = dyld.load_image(argv[2], err, false);
    if (!mac) std::printf("  %s\n", err.c_str());
    CHECK(mac != nullptr);
    if (!mac) return 1;
    game::GameImage gi;
    gi.image = mac;
    p->patch_image(gi);
    CHECK(count("check=platform value=1 name=macos minos=14.0.0 sdk=15.0.0") == 1 && count("check=uikit") == 0);
    CHECK(count("check=header") == 0 && count("check=encryption status=none") == 1);
    CHECK(!has({{2, v(17, 0)}}) && !has({{6, v(17, 0)}}));
    CHECK(has({{1, v(15, 5)}}) && !has({{1, v(26, 0)}}) && !has({}));

    // The same source for Mac Catalyst, with a library that is not on the disk.
    g_lines.clear();
    loader::LoadedImage* const cat = dyld.load_image(argv[1], err, false);
    if (!cat) std::printf("  %s\n", err.c_str());
    CHECK(cat != nullptr);
    if (!cat) return 1;
    CHECK(count("stage=missing kind=library owner=guest_catalyst name=@rpath/libgone.dylib n=1") == 1);
    CHECK(count("kind=library") == 1);  // UIKit is a system library, not a missing file
    gi.image = cat;
    p->patch_image(gi);
    CHECK(count("check=platform value=6 name=maccatalyst minos=17.0.0 sdk=18.0.0") == 1);
    CHECK(count("check=libraries total=2 appkit=0 uikit=1") == 1 && count("ios_support=1") == 1);
    CHECK(count("check=uikit status=unsupported") == 1);
    CHECK(has({{2, v(17, 0)}}) && has({{2, v(18, 5)}}) && !has({{2, v(18, 6)}}) && !has({{2, v(26, 0)}}));
    CHECK(has({{6, v(18, 0)}}) && has({{1, v(15, 0)}}) && !has({{1, v(26, 0)}}));
    CHECK(has({{1, v(26, 0)}, {2, v(18, 0)}}) && !has({{1, v(15, 0)}, {2, v(26, 0)}}));  // the iOS entry decides

    // dlopen and dlsym: a system framework opens under both paths, what is not there is named once.
    g_lines.clear();
    CHECK(darwin::darwin_dlopen("/System/iOSSupport/System/Library/Frameworks/UIKit.framework/UIKit", 1) != nullptr);
    CHECK(darwin::darwin_dlopen("/System/Library/Frameworks/Metal.framework/Metal", 1) != nullptr);
    CHECK(g_lines.empty());
    for (int i = 0; i < 3; ++i) {
        CHECK(darwin::darwin_dlopen("/nowhere/libnone.dylib", 1) == nullptr);
        CHECK(darwin::darwin_dlsym(reinterpret_cast<void*>(-2), "fkh3_not_there") == nullptr);
    }
    CHECK(darwin::darwin_dlsym(mac, "fkh3_not_there_either") == nullptr);
    CHECK(count("kind=library owner=dlopen name=/nowhere/libnone.dylib n=2") == 1 && count("kind=library") == 1);
    CHECK(count("kind=dlsym owner=any name=fkh3_not_there n=1") == 1 && count("kind=dlsym") == 2);
    CHECK(count("owner=guest_mac name=fkh3_not_there_either n=2") == 1);

    // An import nobody has: silent while it is only bound, named at the first call, which returns 0.
    g_lines.clear();
    TrampolinePool pool;
    auto* const stub = reinterpret_cast<uint64_t (*)(uint64_t)>(pool.allocate_stub("/System/Library/Frameworks/X.framework/X", "_XMake"));
    pool.seal();
    CHECK(stub != nullptr && g_lines.empty());
    if (stub) CHECK(stub(5) == 0 && stub(6) == 0);
    CHECK(g_lines.size() == 1 && count("stage=missing kind=call owner=X name=_XMake n=1 ") == 1);

    std::printf("trace hooks: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
