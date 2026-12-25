// HITMAN's profile without the game: registration, matching, the core set, its log lines and the header reader, with
// made-up Mach-O headers. Built by run_hitman_profile_test.py.

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "core/device_info.hpp"
#include "core/logger.hpp"
#include "core/startup_trace.hpp"
#include "darwin/darwin_abi.hpp"
#include "game/game_profile.hpp"
#include "graphics/metal/render_policy.hpp"
#include "game/game_runner.hpp"
#include "loader/macho_mapper.hpp"
#include "profiles/hitman/hitman_macho.hpp"

static std::vector<std::string> g_lines;
static uint64_t g_told_ram = 0;
static machlator::device::DeviceInfo g_phone;
static int g_catalyst = -1;
static bool g_pressure_events = false;

extern "C" uint64_t darwin_reported_memory_override() { return g_told_ram; }

namespace machlator {
void log_msg(LogLevel, const char*, const char* fmt, ...) {
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g_lines.push_back(line);
}
const device::DeviceInfo& device::info() { return g_phone; }
void darwin::set_catalyst_program(bool on) { g_catalyst = on; }
void darwin::set_memory_pressure_events(bool on) { g_pressure_events = on; }
namespace loader {
// The mapper is not part of this test: an image here owns no mapping.
LoadedImage::~LoadedImage() = default;
void FileBytes::reset() {}
}  // namespace loader
}  // namespace machlator

using namespace machlator;
namespace h = machlator::profiles::hitman;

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

struct Header {
    std::vector<uint8_t> cmds;
    uint32_t n = 0;
    void add(uint32_t cmd, const std::vector<uint32_t>& words, const std::string& text = "") {
        const size_t size = (8 + words.size() * 4 + (text.empty() ? 0 : text.size() + 1) + 7) & ~size_t{7};
        std::vector<uint8_t> c(size);
        const uint32_t head[2] = {cmd, static_cast<uint32_t>(size)};
        std::memcpy(c.data(), head, 8);
        if (!words.empty()) std::memcpy(c.data() + 8, words.data(), words.size() * 4);
        if (!text.empty()) std::memcpy(c.data() + 8 + words.size() * 4, text.data(), text.size());
        cmds.insert(cmds.end(), c.begin(), c.end());
        ++n;
    }
    void lib(const std::string& name, uint32_t cmd = macho::kLcLoadDylib) { add(cmd, {24, 0, 0, 0}, name); }
    std::vector<uint8_t> bytes() const {
        macho::MachHeader64 mh{};
        mh.magic = macho::kMhMagic64;
        mh.cputype = macho::kCpuTypeArm64;
        mh.filetype = macho::kMhExecute;
        mh.ncmds = n;
        mh.sizeofcmds = static_cast<uint32_t>(cmds.size());
        std::vector<uint8_t> out(sizeof(mh));
        std::memcpy(out.data(), &mh, sizeof(mh));
        out.insert(out.end(), cmds.begin(), cmds.end());
        return out;
    }
};

static void map_and_log(game::GameProfile& p, std::vector<uint8_t>& b, uint64_t fileoff = 0) {
    loader::LoadedImage img;
    img.base = reinterpret_cast<uintptr_t>(b.data());
    loader::ParsedSegment text;
    text.segname = "__TEXT";
    text.fileoff = fileoff;
    text.filesize = b.size();
    img.parsed.segments.push_back(text);
    game::GameImage gi;
    gi.image = &img;
    g_lines.clear();
    p.patch_image(gi);
}

int main() {
    // Registration and matching: the bundle id or the profile's own id, whole and in this spelling.
    game::GameProfile* const p = game::find_profile("dk.ioi.ios.hitman");
    CHECK(p != nullptr);
    if (!p) return 1;
    CHECK(std::string(p->id()) == "hitman");
    CHECK(game::find_profile("hitman") == p);
    for (const char* other : {"", " ", "dk.ioi.ios", "dk.ioi.ios.hitman2", "dk.ioi.ios.hitman.demo", "xdk.ioi.ios.hitman",
                              "DK.IOI.IOS.HITMAN", "dk.ioi.hitman", "com.feralinteractive.hitman", "Hitman WOA"}) {
        CHECK(game::find_profile(other) == nullptr);
    }
    CHECK(game::find_profile("games.pouncelight.tinyglade") == nullptr);

    // Nothing the core gives a game without a profile is lost, and nothing is told to the game but its own id.
    game::RunnerConfig cfg;
    CHECK(p->whole_core_set(cfg));
    g_phone.ram_bytes = 11600ull << 20;  // a 12 GB phone, as the kernel counts it
    CHECK(!p->low_memory_mode() && !p->goes_on_without_pipelines() && p->relaxed_precision_shaders() == nullptr);
    CHECK(p->reads_controllers() == -1 && p->shader_caches(cfg).empty() && !p->vars_ready());
    CHECK(std::string(p->reported_bundle_id()) == "dk.ioi.ios.hitman");
    int mark = 0;
    CHECK(p->intercept_export("x", "y", &mark) == &mark);

    // The launcher's "memory the game sees" and a smaller phone.
    g_told_ram = 8192ull << 20;
    CHECK(p->low_memory_mode());
    g_told_ram = 12288ull << 20;
    CHECK(!p->low_memory_mode());
    g_told_ram = 0;
    g_phone.ram_bytes = 7400ull << 20;
    CHECK(p->low_memory_mode());
    // Its Steam has to be real; no other profile is asked for that.
    CHECK(p->requires_steam_client());

    // Looking a profile up is no start: the line comes from prepare(), once.
    CHECK(g_lines.empty() && !trace::on());
    namespace policy = machlator::gfx::metal::render_policy;
    CHECK(!policy::current.complete && policy::current.filter == policy::Filter::game);
    p->prepare(cfg);
    p->prepare(cfg);
    CHECK(g_lines.size() == 1 && g_lines[0] == "FKH3 stage=profile status=ok id=hitman");
    CHECK(trace::on());
    const char* complete = std::getenv("MACHLATOR_H3_COMPLETE_DRAWS");
    const char* filter = std::getenv("MACHLATOR_H3_FILTER");
    const auto expected = policy::hitman(complete ? complete : "", filter ? filter : "");
    CHECK(policy::current.complete == expected.complete && policy::current.filter == expected.filter);

    // A program for macOS.
    Header mac;
    mac.add(macho::kLcBuildVersion, {1, 0x000F0500, 0x001A0000, 0});
    mac.lib("/System/Library/Frameworks/AppKit.framework/Versions/C/AppKit");
    mac.lib("/usr/lib/libSystem.B.dylib");
    std::vector<uint8_t> b = mac.bytes();
    h::MachOFacts f = h::read_macho_facts(b.data(), b.size());
    CHECK(f.complete && f.built_for(1) && !f.built_for(6) && f.dylibs == 2 && f.appkit && !f.uikit && f.ios_support == 0);
    map_and_log(*p, b);
    CHECK(count("check=platform value=1 name=macos minos=15.5.0 sdk=26.0.0") == 1);
    CHECK(count("check=uikit") == 0 && count("check=encryption status=none") == 1);
    CHECK(g_catalyst == 0);
    for (size_t cut = 0; cut < b.size(); ++cut) CHECK(!h::read_macho_facts(b.data(), cut).complete);

    // Mac Catalyst.
    Header cat;
    cat.add(macho::kLcBuildVersion, {6, 0x00120000, 0x00120000, 0});
    cat.lib("/System/iOSSupport/System/Library/Frameworks/UIKit.framework/Versions/A/UIKit", macho::kLcLoadWeakDylib);
    b = cat.bytes();
    map_and_log(*p, b);
    CHECK(count("name=maccatalyst") == 1 && count("uikit=1 uikit_weak=1 ios_support=1") == 1);
    CHECK(count("check=uikit status=unsupported reason=runtime_has_no_uikit") == 1);
    CHECK(g_catalyst == 1);

    // An encrypted program is reported, never touched.
    Header enc;
    enc.add(h::kLcEncryptionInfo64, {0x4000, 0x4000, 1, 0});
    b = enc.bytes();
    const std::vector<uint8_t> before = b;
    map_and_log(*p, b);
    CHECK(count("check=encryption status=unsupported cryptid=1") == 1 && count("status=none") == 0);
    CHECK(count("check=platform status=unknown") == 1);
    CHECK(b == before);

    // Broken commands: unknown, not "none".
    b = mac.bytes();
    const uint32_t zero = 0, huge = 0xFFFFFFF0u;
    std::memcpy(b.data() + sizeof(macho::MachHeader64) + 4, &zero, 4);
    CHECK(!h::read_macho_facts(b.data(), b.size()).complete);
    std::memcpy(b.data() + sizeof(macho::MachHeader64) + 4, &huge, 4);
    map_and_log(*p, b);
    CHECK(count("check=header status=unknown") == 1 && count("status=none") == 0);
    Header bad_name;
    bad_name.add(macho::kLcLoadDylib, {4096, 0, 0, 0}, "x");
    b = bad_name.bytes();
    CHECK(!h::read_macho_facts(b.data(), b.size()).complete);
    b = mac.bytes();
    map_and_log(*p, b, 4096);  // __TEXT without the header
    CHECK(count("check=header status=unknown") == 1);

    g_lines.clear();
    p->image_ready(game::GameImage{});
    CHECK(g_lines.size() == 1 && g_lines[0] == "FKH3 stage=metadata status=ok next=static_initializers");

    std::printf(g_failed ? "%d check(s) failed\n" : "HITMAN profile test passed\n", g_failed);
    return g_failed ? 1 : 0;
}
