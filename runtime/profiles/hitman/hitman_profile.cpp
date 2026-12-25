// HITMAN World of Assassination (IO Interactive), the macOS arm64 build from Steam (app 1659040).
//
// Selection and start-up diagnosis only: it changes nothing of the game and gives it the same core as a game without a
// profile (whole_core_set), with two exceptions that a game without a profile can have by a setting: it is never told
// that Steam is there when it is not (requires_steam_client), and a phone told to be small gets the Metal layer's
// low-memory heaps (low_memory_mode). Its lines are "FKH3 stage=... status=...", one fact each, for the launcher's log view:
//
//   profile   the runner called prepare(): the profile is in use. Says nothing about Steam, a frame or a running game.
//   image     the program and its libraries are mapped and bound; what its load commands say (hitman_macho.hpp).
//   metadata  its Objective-C classes are registered; its static initializers run next.
//
// prepare() also turns on the core's startup trace (core/startup_trace.hpp), whose lines carry the same tag and go on
// from there: vulkan, missing, initializers, main, steam, metal, first_frame, picture, shaders, memory, end. README.md
// here lists them. The last line there is tells how far the start came.

#include <atomic>
#include <string>

#include "../../core/device_info.hpp"
#include "../../core/logger.hpp"
#include "../../core/startup_trace.hpp"
#include "../../darwin/darwin_abi.hpp"
#include "../../frameworks/pad_presence.hpp"
#include "../../game/game_profile.hpp"
#include "../../game/game_runner.hpp"
#include "../../loader/macho_mapper.hpp"
#include "hitman_macho.hpp"
#include "../../graphics/metal/render_policy.hpp"
#include <cstdlib>

extern "C" uint64_t darwin_reported_memory_override();  // darwin_sysctl_env.cpp: the launcher's setting, 0 = the device's

namespace machlator::profiles::hitman {
namespace {

constexpr const char* kTag = "MLR_HITMAN";

void log_facts(const MachOFacts& f) {
    if (!f.complete) MLR_LOGW(kTag, "FKH3 stage=image check=header status=unknown reason=load_commands_unreadable");
    for (const BuildFact& b : f.builds) {
        MLR_LOGI(kTag, "FKH3 stage=image check=platform value=%u name=%s minos=%s sdk=%s", b.platform,
                 platform_name(b.platform), version_text(b.minos).c_str(), version_text(b.sdk).c_str());
    }
    if (f.complete && f.builds.empty()) MLR_LOGW(kTag, "FKH3 stage=image check=platform status=unknown reason=not_named");
    MLR_LOGI(kTag, "FKH3 stage=image check=libraries total=%u appkit=%d uikit=%d uikit_weak=%d ios_support=%u cpusubtype=0x%x",
             f.dylibs, f.appkit, f.uikit, f.uikit_weak, f.ios_support, f.cpusubtype);
    // Its @available(iOS N, *) questions get the iOS version that macOS 15.5 carries for Mac Catalyst programs.
    darwin::set_catalyst_program(f.built_for(kPlatformMacCatalyst));
    if (f.built_for(kPlatformMacCatalyst) || f.built_for(kPlatformIOS) || f.uikit) {
        MLR_LOGW(kTag, "FKH3 stage=image check=uikit status=unsupported reason=runtime_has_no_uikit");
    }
    if (f.has_encryption_command && f.cryptid != 0) {
        MLR_LOGE(kTag, "FKH3 stage=image check=encryption status=unsupported cryptid=%u", f.cryptid);
    } else if (f.complete) {
        MLR_LOGI(kTag, "FKH3 stage=image check=encryption status=none");
    }
}

class HitmanProfile final : public game::GameProfile {
public:
    const char* id() const override { return "hitman"; }
    // The CFBundleIdentifier of the Steam build, as read from the copy under test. With another id the profile stays out
    // and the game runs on the core alone. The match is exact (is_bundle).
    const char* bundle_id() const override { return "dk.ioi.ios.hitman"; }
    // Everything a game without a profile gets.
    bool whole_core_set(const game::RunnerConfig&) const override { return true; }
    const char* display_name() const override { return "HITMAN World of Assassination"; }
    const char* bundle_name() const override { return "Hitman WOA.app"; }
    const char* executable_name() const override { return "Hitman WOA"; }

    bool requires_steam_client() const override { return true; }
    // Below 10 GiB of memory told to the game: the rule of the core's documentation (docs/memory-8gb.md). The phone under
    // test has 12 GB, so this stays off until the launcher's "memory the game sees" says less.
    bool low_memory_mode() override {
        const uint64_t told = darwin_reported_memory_override();
        const uint64_t bytes = told ? told : device::info().ram_bytes;
        return bytes != 0 && bytes < (10ull << 30);
    }

    void prepare(const game::RunnerConfig&) override {
        if (prepared_.exchange(true)) return;
        MLR_LOGI(kTag, "FKH3 stage=profile status=ok id=hitman");
        trace::enable(kTag);
        const char* complete = std::getenv("MACHLATOR_H3_COMPLETE_DRAWS");
        const char* filter = std::getenv("MACHLATOR_H3_FILTER");
        gfx::metal::render_policy::current = gfx::metal::render_policy::hitman(complete ? complete : "", filter ? filter : "");
        // A pad the launcher takes away leaves the game as on a Mac, with GameController's notification.
        frameworks::allow_pad_disconnect(true);
        // A phone told to be small tells the game when memory runs low, as macOS does (DISPATCH_SOURCE_TYPE_MEMORYPRESSURE),
        // if it asked to be told. What it gives up then is its own choice.
        if (low_memory_mode()) darwin::set_memory_pressure_events(true);
    }

    void patch_image(const game::GameImage& gi) override {
        if (!gi.image) return;
        MLR_LOGI(kTag, "FKH3 stage=image status=mapped");
        // The header is the start of __TEXT, which stays mapped; the file's own bytes are gone by now.
        for (const loader::ParsedSegment& s : gi.image->parsed.segments) {
            if (s.segname != "__TEXT") continue;
            if (s.fileoff == 0 && gi.image->base != 0) {
                log_facts(read_macho_facts(reinterpret_cast<const void*>(gi.image->base), static_cast<size_t>(s.filesize)));
                return;
            }
            break;
        }
        log_facts(MachOFacts{});
    }

    void image_ready(const game::GameImage&) override {
        MLR_LOGI(kTag, "FKH3 stage=metadata status=ok next=static_initializers");
    }

private:
    std::atomic<bool> prepared_{false};
};

HitmanProfile g_profile;
const game::ProfileRegistration g_registration{&g_profile};

}  // namespace
}  // namespace machlator::profiles::hitman
