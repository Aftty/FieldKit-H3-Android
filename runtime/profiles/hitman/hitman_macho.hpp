#pragma once
// What the load commands of HITMAN's program say about the platform it was built for. Read-only and device-free:
// tests/test_hitman/hitman_profile_test.cpp.
//
// Why: the runtime has AppKit but no UIKit. A Mac Catalyst program (platform 6, or libraries under /System/iOSSupport)
// loads all the same, its UIKit classes become placeholders that answer nil, and it then stops without a clear error.
// These facts tell that case from a missing function or a graphics fault.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "../../loader/macho_types.hpp"

namespace machlator::profiles::hitman {

inline constexpr uint32_t kPlatformMacOS = 1, kPlatformIOS = 2, kPlatformMacCatalyst = 6;
// mach-o/loader.h; the loader itself has no use for these.
inline constexpr uint32_t kLcVersionMinMacOS = 0x24, kLcVersionMinIPhoneOS = 0x25;
inline constexpr uint32_t kLcEncryptionInfo = 0x21, kLcEncryptionInfo64 = 0x2C;

struct BuildFact {
    uint32_t platform = 0, minos = 0, sdk = 0;  // versions: major << 16 | minor << 8 | patch
};

struct MachOFacts {
    bool complete = false;  // every load command was read; false: what is missing is unknown, not absent
    uint32_t cpusubtype = 0;
    std::vector<BuildFact> builds;  // a program may carry more than one
    bool has_encryption_command = false;
    uint32_t cryptid = 0;
    uint32_t dylibs = 0;
    uint32_t ios_support = 0;  // libraries under /System/iOSSupport/
    bool uikit = false, uikit_weak = false, appkit = false;

    bool built_for(uint32_t platform) const {
        for (const BuildFact& b : builds) {
            if (b.platform == platform) return true;
        }
        return false;
    }
};

inline const char* platform_name(uint32_t platform) {
    switch (platform) {
        case kPlatformMacOS: return "macos";
        case kPlatformIOS: return "ios";
        case kPlatformMacCatalyst: return "maccatalyst";
        default: return "other";
    }
}

inline std::string version_text(uint32_t v) {
    return std::to_string(v >> 16) + "." + std::to_string((v >> 8) & 0xff) + "." + std::to_string(v & 0xff);
}

// `header`: a thin 64-bit Mach-O (or its mapped __TEXT), of which `size` bytes may be read.
inline MachOFacts read_macho_facts(const void* header, size_t size) {
    MachOFacts out;
    macho::MachHeader64 mh{};
    if (!header || size < sizeof(mh)) return out;
    const auto* const at = static_cast<const uint8_t*>(header);
    std::memcpy(&mh, at, sizeof(mh));
    if (mh.magic != macho::kMhMagic64 || mh.sizeofcmds > size - sizeof(mh)) return out;
    out.cpusubtype = mh.cpusubtype;

    const uint8_t* cmd = at + sizeof(mh);
    size_t left = mh.sizeofcmds;
    for (uint32_t i = 0; i < mh.ncmds; ++i) {
        macho::LoadCommand lc{};
        if (left < sizeof(lc)) return out;
        std::memcpy(&lc, cmd, sizeof(lc));
        if (lc.cmdsize < sizeof(lc) || lc.cmdsize > left) return out;
        const auto word = [&](size_t off) {
            uint32_t v = 0;
            std::memcpy(&v, cmd + off, sizeof(v));
            return v;
        };
        switch (lc.cmd) {
            case macho::kLcBuildVersion:  // platform, minos, sdk, ntools
                if (lc.cmdsize < 24) return out;
                out.builds.push_back({word(8), word(12), word(16)});
                break;
            case kLcVersionMinMacOS:
            case kLcVersionMinIPhoneOS:  // version, sdk
                if (lc.cmdsize < 16) return out;
                out.builds.push_back({lc.cmd == kLcVersionMinMacOS ? kPlatformMacOS : kPlatformIOS, word(8), word(12)});
                break;
            case kLcEncryptionInfo:
            case kLcEncryptionInfo64:  // cryptoff, cryptsize, cryptid
                if (lc.cmdsize < 20) return out;
                out.has_encryption_command = true;
                out.cryptid = word(16);
                break;
            case macho::kLcLoadDylib:
            case macho::kLcLoadWeakDylib:
            case macho::kLcReexportDylib:
            case macho::kLcLazyLoadDylib:
            case macho::kLcLoadUpwardDylib: {
                if (lc.cmdsize < sizeof(macho::DylibCommand)) return out;
                const uint32_t name_at = word(8);
                if (name_at < sizeof(macho::DylibCommand) || name_at >= lc.cmdsize) return out;
                const char* const text = reinterpret_cast<const char*>(cmd + name_at);
                const std::string_view name(text, ::strnlen(text, lc.cmdsize - name_at));
                ++out.dylibs;
                if (name.rfind("/System/iOSSupport/", 0) == 0) ++out.ios_support;
                if (name.find("/UIKit.framework/") != std::string_view::npos) {
                    out.uikit = true;
                    out.uikit_weak = lc.cmd == macho::kLcLoadWeakDylib;
                }
                if (name.find("/AppKit.framework/") != std::string_view::npos) out.appkit = true;
                break;
            }
            default: break;
        }
        cmd += lc.cmdsize;
        left -= lc.cmdsize;
    }
    out.complete = true;
    return out;
}

}  // namespace machlator::profiles::hitman
