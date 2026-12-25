#include "../../runtime/game/turnip_options.hpp"

#include <cassert>
#include <cstdlib>
#include <cstdio>

#include <unistd.h>

int main() {
    using machlator::game::turnip_options;
    unsetenv("TU_DEBUG");
    unsetenv("TU_AUTOTUNE_ALGO");
    unsetenv("IR3_SHADER_DEBUG");
    auto options_for = [](std::string_view flags, std::string_view algo, bool choice) {
        return turnip_options(flags, algo, "", true, choice);
    };
    const auto fallback = options_for("", "", false);
    assert(fallback.forced_by_runtime && !fallback.trace_passes && fallback.debug == "sysmem");
    assert(options_for("", "", true).debug.empty());
    assert(options_for("perf", "", false).debug == "perf,sysmem");
    assert(options_for("gmem_warmup", "", false).debug == "gmem_warmup,sysmem");
    assert(!options_for("perfc,perfcraw", "", false).trace_passes);
    for (auto algo : {"bandwidth", "profiled", "profiled_imm", "prefer_gmem", "prefer_sysmem"}) {
        const auto automatic = options_for("", algo, false);
        assert(!automatic.forced_by_runtime && automatic.debug.empty());
        const auto trace = options_for("perf", algo, false);
        assert(trace.trace_passes && trace.debug == "perf" && !trace.forced_by_runtime);
        for (auto forced : {"gmem", "sysmem", "perf,gmem", "perfc:sysmem", "gmem perf", ",,sysmem,"}) {
            const auto options = options_for(forced, algo, false);
            assert(!options.forced_by_runtime && options.debug == forced);
            assert(options_for(forced, "", false).debug == forced);
        }
    }
    assert(turnip_options("", "", "", false, false).debug.empty());
    setenv("TU_DEBUG", "perf,gmem", 1);
    setenv("TU_AUTOTUNE_ALGO", "profiled", 1);
    setenv("IR3_SHADER_DEBUG", "thread64", 1);
    const auto env = options_for("", "", false);
    assert(env.trace_passes && env.debug == "perf,gmem" && env.autotune == "profiled" && env.ir3 == "thread64");
    const auto fields = turnip_options("sysmem", "bandwidth", "nopreamble", true, false);
    assert(!fields.trace_passes && fields.debug == "sysmem" && fields.autotune == "bandwidth" && fields.ir3 == "nopreamble");
    const auto system = turnip_options("", "", "", false, false);
    assert(system.debug.empty() && system.autotune.empty() && system.ir3.empty());
    unsetenv("TU_DEBUG");
    assert(options_for("", "", false).debug.empty());
    // MACHLATOR_TURNIP_PASSES: a comparison only, the default stays sysmem; anything set for Turnip itself wins.
    const auto passes = [&](const char* word, std::string_view flags = "", std::string_view algo = "", bool turnip = true) {
        setenv("MACHLATOR_TURNIP_PASSES", word, 1);
        unsetenv("TU_AUTOTUNE_ALGO");
        const auto o = turnip_options(flags, algo, "", turnip, false);
        unsetenv("MACHLATOR_TURNIP_PASSES");
        return o;
    };
    unsetenv("TU_AUTOTUNE_ALGO");
    assert(options_for("", "", false).passes.empty() && options_for("", "", false).debug == "sysmem");
    assert(passes("driver").debug.empty() && passes("driver").autotune.empty() && !passes("driver").forced_by_runtime);
    assert(passes("gmem").debug == "gmem" && passes("gmem", "perf").debug == "perf,gmem" && !passes("gmem").forced_by_runtime);
    assert(passes("sysmem").debug == "sysmem" && !passes("sysmem").forced_by_runtime);
    assert(passes("profiled").autotune == "profiled" && passes("profiled").debug.empty());
    assert(passes("gmem", "sysmem").debug == "sysmem" && passes("gmem", "sysmem").passes.empty());
    assert(passes("gmem", "", "bandwidth").debug.empty() && passes("gmem", "", "bandwidth").autotune == "bandwidth");
    assert(passes("nonsense").debug == "sysmem" && passes("nonsense").forced_by_runtime && passes("").debug == "sysmem");
    assert(passes("gmem", "", "", false).debug.empty() && passes("profiled", "", "", false).autotune.empty());
    // Which driver is Turnip: by its name, else by what the library holds (also across the pieces it is read in).
    using machlator::game::find_turnip;
    using machlator::game::FoundTurnip;
    assert(find_turnip("/none", "libvulkan_freedreno.so") == FoundTurnip::kName);
    assert(find_turnip("/none/Mesa_Turnip_v27", "vulkan.so") == FoundTurnip::kName);
    assert(find_turnip("", "") == FoundTurnip::kNo && find_turnip("/none", "vulkan.adreno.so") == FoundTurnip::kNo);
    char dir[] = "/tmp/driverXXXXXX";
    assert(mkdtemp(dir));
    const std::string file = std::string(dir) + "/vulkan.ad08xx.so";
    const std::string_view word = "TU_DEBUG";
    for (size_t at : {size_t{0}, size_t{5000}, (size_t{1} << 20) + 3, (size_t{1} << 20) + 8, size_t{3} << 20}) {
        std::string bytes((size_t{3} << 20) + 100, 'T');
        bytes.replace(at, word.size(), word);
        FILE* f = std::fopen(file.c_str(), "wb");
        assert(f && std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size() && std::fclose(f) == 0);
        assert(find_turnip(dir, "vulkan.ad08xx.so") == FoundTurnip::kFile);
    }
    FILE* f = std::fopen(file.c_str(), "wb");
    assert(f && std::fputs("TU_DEBU QUALCOMM", f) >= 0 && std::fclose(f) == 0);
    assert(find_turnip(dir, "vulkan.ad08xx.so") == FoundTurnip::kNo);
    std::remove(file.c_str());
    rmdir(dir);
    assert(machlator::game::turnip_flag("perf,sysmem", "sysmem") && !machlator::game::turnip_flag("sysmem_x", "sysmem"));
    std::puts("Turnip mode and profiling checks passed.");
}
