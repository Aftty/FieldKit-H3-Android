#pragma once

// Whether a translated shader can tell how many threads the GPU runs together, read from its SPIR-V. One that cannot gives the
// same result with any number, so its pipeline may leave the choice to the driver (MACHLATOR_FREE_WAVES); the others count on
// VkContext::kTranslatorWave. It knows no Vulkan (tests/test_metal_logic/lanes_test.cpp). metal_runtime*: not a part of the
// translator (tools/translator_id.py), a change here leaves the shader cache alone.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace machlator::gfx::metal::lanes {

enum Lanes : uint8_t { kNotLooked = 0, kFree = 1, kBound = 2 };

// The function index has no room of its own for the answer: it stands in the top bits of the byte with the kernel's kind.
inline constexpr uint8_t kKindBits = 0x3F;
inline constexpr uint8_t packed(uint8_t kind, uint8_t lanes) { return static_cast<uint8_t>((kind & kKindBits) | (lanes & 3) << 6); }
inline constexpr uint8_t kind_of(uint8_t packed) { return packed & kKindBits; }
inline constexpr uint8_t lanes_of(uint8_t packed) { return packed >> 6; }

// On the safe side: whatever has to do with groups of threads smaller than a thread group binds, used or only declared, and so
// does a module that cannot be read. Derivatives come from groups of four, which no number of threads changes.
inline Lanes lanes_of(const std::vector<uint32_t>& spv) {
    if (spv.size() < 6 || spv[0] != 0x07230203u) return kBound;
    const auto capability = [](uint32_t c) {
        switch (c) {
            case 18:                                      // Groups
            case 4423: case 4431:                         // SubgroupBallotKHR, SubgroupVoteKHR
            case 5297:                                    // GroupNonUniformPartitionedNV
            case 6026:                                    // GroupNonUniformRotateKHR
            case 6400:                                    // GroupUniformArithmeticKHR
                return true;
            default: return c >= 61 && c <= 68;           // GroupNonUniform*
        }
    };
    const auto builtin = [](uint32_t b) {
        return (b >= 36 && b <= 41) || (b >= 4416 && b <= 4420);  // SubgroupSize .. SubgroupLocalInvocationId, the masks
    };
    std::vector<uint32_t> scopes;         // of the barriers
    std::vector<uint32_t> scope3;         // the constants that say "subgroup"
    std::vector<uint32_t> known;          // all plain 32-bit constants a scope could be
    for (size_t i = 5; i < spv.size();) {
        const uint32_t op = spv[i] & 0xFFFF, wc = spv[i] >> 16;
        if (wc == 0 || i + wc > spv.size()) return kBound;
        const uint32_t* a = &spv[i + 1];
        switch (op) {
            case 17:  // OpCapability
                if (wc < 2 || capability(a[0])) return kBound;
                break;
            case 71:  // OpDecorate .. BuiltIn b
                if (wc >= 4 && a[1] == 11 && builtin(a[2])) return kBound;
                break;
            case 72:  // OpMemberDecorate .. BuiltIn b
                if (wc >= 5 && a[2] == 11 && builtin(a[3])) return kBound;
                break;
            case 43:  // OpConstant
                if (wc == 4) (a[2] == 3 ? scope3 : known).push_back(a[1]);
                break;
            case 224:  // OpControlBarrier execution, memory, semantics
                if (wc < 4) return kBound;
                scopes.push_back(a[0]);
                scopes.push_back(a[1]);
                break;
            case 225:  // OpMemoryBarrier memory, semantics
                if (wc < 3) return kBound;
                scopes.push_back(a[0]);
                break;
            default:
                // OpGroupNonUniform*, OpGroup*, OpSubgroup*KHR
                if ((op >= 333 && op <= 366) || (op >= 259 && op <= 271) || (op >= 4421 && op <= 4432)) return kBound;
                break;
        }
        i += wc;
    }
    const auto in = [](const std::vector<uint32_t>& v, uint32_t id) {
        for (const uint32_t x : v) {
            if (x == id) return true;
        }
        return false;
    };
    for (const uint32_t s : scopes) {
        if (in(scope3, s) || !in(known, s)) return kBound;  // of a subgroup, or not a plain constant
    }
    return kFree;
}

}  // namespace machlator::gfx::metal::lanes
