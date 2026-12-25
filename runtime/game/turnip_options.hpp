#pragma once

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace machlator::game {

// Whether the file holds `text` (read in 1 MiB pieces that overlap by the text's length; false if it cannot be read).
inline bool file_contains(const std::string& path, const std::string& text) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f || text.empty()) {
        if (f) std::fclose(f);
        return false;
    }
    std::vector<char> buf((1u << 20) + text.size());
    size_t keep = 0;
    bool found = false;
    for (;;) {
        const size_t got = std::fread(buf.data() + keep, 1, buf.size() - keep, f);
        if (got == 0) break;
        const size_t have = keep + got;
        if (std::search(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(have), text.begin(), text.end()) !=
            buf.begin() + static_cast<std::ptrdiff_t>(have)) {
            found = true;
            break;
        }
        keep = std::min(have, text.size() - 1);
        std::memmove(buf.data(), buf.data() + have - keep, keep);
    }
    std::fclose(f);
    return found;
}

// Whether the driver `lib` in `dir` (empty: the phone's own) is Mesa's Turnip, and what says so: its name, or the names of the
// variables only Turnip reads inside the library (packages from other builders are called vulkan.ad08xx.so and the like).
enum class FoundTurnip { kNo, kName, kFile };
inline FoundTurnip find_turnip(const std::string& dir, const std::string& lib) {
    if (lib.empty()) return FoundTurnip::kNo;
    std::string name = dir + "/" + lib;
    for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (name.find("freedreno") != std::string::npos || name.find("turnip") != std::string::npos) return FoundTurnip::kName;
    return file_contains(dir + "/" + lib, "TU_DEBUG") ? FoundTurnip::kFile : FoundTurnip::kNo;
}

// Whether `flag` is one of the flags of a TU_DEBUG value.
inline bool turnip_flag(std::string_view flags, std::string_view flag) {
    while (!flags.empty()) {
        const auto end = flags.find_first_of(",: ");
        if (flags.substr(0, end) == flag) return true;
        if (end == std::string_view::npos) break;
        flags.remove_prefix(end + 1);
    }
    return false;
}

// MACHLATOR_TURNIP_PASSES, to compare how Turnip draws render passes without a launcher field: "sysmem" (into memory, what the
// runtime asks for by itself), "gmem" (tile by tile, forced: also past what the driver itself keeps out of there), "driver" (the
// driver chooses for each pass), or one of the ways it chooses by (TU_AUTOTUNE_ALGO).
inline bool turnip_passes_word(std::string_view w) {
    for (const char* known : {"sysmem", "gmem", "driver", "bandwidth", "profiled", "profiled_imm", "prefer_gmem", "prefer_sysmem"}) {
        if (w == known) return true;
    }
    return false;
}

struct TurnipOptions {
    std::string debug, autotune, ir3;
    std::string passes;  // the word of MACHLATOR_TURNIP_PASSES that was followed, "" = none
    bool trace_passes = false;
    bool forced_by_runtime = false;
};

// A dedicated launcher field wins over the launch script or the player's environment.
// Resolve all three before choosing either shader cache or starting the Vulkan loader.
inline TurnipOptions turnip_options(std::string_view debug, std::string_view autotune, std::string_view ir3,
                                    bool turnip, bool driver_choice) {
    auto pick = [turnip](std::string_view value, const char* key) -> std::string {
        if (turnip && value.empty()) {
            if (const char* env = std::getenv(key)) return env;
        }
        return std::string(value);
    };
    TurnipOptions out{pick(debug, "TU_DEBUG"), pick(autotune, "TU_AUTOTUNE_ALGO"), pick(ir3, "IR3_SHADER_DEBUG"), {}};
    out.trace_passes = turnip_flag(out.debug, "perf");
    bool forced = turnip_flag(out.debug, "gmem") || turnip_flag(out.debug, "sysmem");
    // TU_DEBUG and TU_AUTOTUNE_ALGO say it more exactly: they win.
    if (const char* env = std::getenv("MACHLATOR_TURNIP_PASSES"); turnip && env && !forced && out.autotune.empty() && turnip_passes_word(env)) {
        out.passes = env;
        if (out.passes == "gmem" || out.passes == "sysmem") {
            if (!out.debug.empty()) out.debug += ',';
            out.debug += out.passes;
            forced = true;
        } else if (out.passes == "driver") {
            driver_choice = true;
        } else {
            out.autotune = out.passes;
        }
    }
    // sysmem overrides the autotuner, even with an explicit TU_AUTOTUNE_ALGO.
    if (turnip && !forced && out.autotune.empty() && !driver_choice) {
        if (!out.debug.empty()) out.debug += ',';
        out.debug += "sysmem";
        out.forced_by_runtime = true;
    }
    return out;
}

}  // namespace machlator::game
