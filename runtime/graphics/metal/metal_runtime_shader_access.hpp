#pragma once

// What a shader does to memory other shaders see, read from its SPIR-V. From Machlator 0.6.x (MIT), where it is a part of
// metal_runtime_pass_overlap.hpp. It knows no Vulkan (tests/test_metal_logic/shader_access_test.cpp). metal_runtime*: not a
// part of the translator (tools/translator_id.py), a change here leaves the shader cache alone.

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace machlator::gfx::metal::shader_access {

// What a shader does to memory other shaders see. kNotLooked is not an answer: whoever asks takes it as "both".
enum Access : uint8_t { kNotLooked = 0, kLooked = 1, kReadsImages = 2, kWritesMemory = 4 };
constexpr uint8_t kAll = kLooked | kReadsImages | kWritesMemory;

// Read from the SPIR-V, on the safe side: an image instruction of any kind but a question about its size counts as a read, an
// atomic or a store through a pointer that is not known to lead to the shader's own variables as a write.
inline uint8_t access_of(const std::vector<uint32_t>& spv) {
    if (spv.size() < 6 || spv[0] != 0x07230203u) return kAll;
    std::unordered_map<uint32_t, uint32_t> storage;  // pointer type -> storage class
    std::unordered_map<uint32_t, uint32_t> type_of;  // pointer -> its type
    std::vector<uint32_t> stores;
    uint8_t found = kLooked;
    for (size_t i = 5; i < spv.size();) {
        const uint32_t op = spv[i] & 0xFFFF, wc = spv[i] >> 16;
        if (wc == 0 || i + wc > spv.size()) return kAll;
        const uint32_t* a = &spv[i + 1];
        switch (op) {
            case 32:  // OpTypePointer
            case 39:  // OpTypeForwardPointer
                if (wc >= 3) storage[a[0]] = a[1];
                break;
            case 1: case 12: case 55: case 57: case 59: case 61: case 65: case 66: case 67: case 70: case 83: case 120:
            case 124: case 169: case 245:
                // OpUndef, OpExtInst, FunctionParameter, FunctionCall, Variable, Load, access chains, CopyObject,
                // ConvertUToPtr, Bitcast, Select, Phi: what can make a pointer. Any other one is not known: a write.
                if (wc >= 3) type_of[a[1]] = a[0];
                break;
            case 62: case 63: case 64:  // OpStore, OpCopyMemory, OpCopyMemorySized: the target first
                if (wc >= 2) stores.push_back(a[0]);
                break;
            case 60:  // OpImageTexelPointer: for an atomic
                found |= kReadsImages | kWritesMemory;
                break;
            case 99:                                      // OpImageWrite
            case 318: case 319:                           // OpAtomicFlagTestAndSet, OpAtomicFlagClear
            case 5614: case 5615: case 6035:              // OpAtomicFMinEXT, OpAtomicFMaxEXT, OpAtomicFAddEXT
                found |= kWritesMemory;
                break;
            default:
                // OpImageSampleImplicitLod .. OpImageRead, OpImageSparse*
                if ((op >= 87 && op <= 98) || (op >= 305 && op <= 316) || op == 320) found |= kReadsImages;
                if (op >= 227 && op <= 242) found |= kWritesMemory;  // OpAtomicLoad .. OpAtomicXor
                break;
        }
        i += wc;
    }
    for (const uint32_t p : stores) {
        const auto t = type_of.find(p);
        const auto s = t != type_of.end() ? storage.find(t->second) : storage.end();
        const bool own = s != storage.end() && (s->second == 7 /*Function*/ || s->second == 6 /*Private*/ ||
                                                s->second == 3 /*Output*/);
        if (!own) return found | kWritesMemory;
    }
    return found;
}

}  // namespace machlator::gfx::metal::shader_access
