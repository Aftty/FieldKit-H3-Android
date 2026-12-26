#pragma once

// The textures a kernel names among its own arguments, from what its AIR says about them (MACHLATOR_GPU_DETAIL). It knows no
// Vulkan (tests/test_metal_logic/kernel_images_test.cpp). metal_runtime*: not a part of the translator.

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "../../core/gpu_detail.hpp"
#include "air_module.hpp"

namespace machlator::gfx::metal {

struct KernelImages {
    struct Arg {
        uint32_t index = 0;
        perf::DetailImage::Access access = perf::DetailImage::kRead;
    };
    std::vector<Arg> args;
    bool in_table = false;  // it has more, in argument buffers: which, only the game's memory says
};

inline KernelImages kernel_images(const std::vector<air::AirParamMeta>& params, uint32_t slots) {
    KernelImages k;
    const auto holds_texture = [](const auto& self, const std::vector<air::AirParamMeta::StructMember>& ms) -> bool {
        for (const auto& m : ms) {
            if (m.kind == "air.texture" || self(self, m.members)) return true;
        }
        return false;
    };
    for (const air::AirParamMeta& p : params) {
        if (p.unused) continue;
        if (p.semantic == "air.texture") {
            const auto access = p.access == "air.write"        ? perf::DetailImage::kWrite
                                : p.access == "air.read_write" ? perf::DetailImage::kReadWrite
                                                               : perf::DetailImage::kRead;
            for (uint32_t i = 0; i < std::max(1u, p.location_count) && p.location_idx < slots && i < slots - p.location_idx; ++i) {
                k.args.push_back({p.location_idx + i, access});
            }
        }
        k.in_table |= holds_texture(holds_texture, p.struct_members);
        for (const auto& m : p.arg_members) k.in_table |= m.kind == "air.texture";
    }
    return k;
}

}  // namespace machlator::gfx::metal
