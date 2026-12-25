// metal_runtime_shader_access.hpp: whether a shader writes memory others see (MACHLATOR_JOIN_PASSES asks before it joins).
#include <cstdio>
#include <initializer_list>
#include <vector>

#include "graphics/metal/metal_runtime_shader_access.hpp"

using namespace machlator::gfx::metal::shader_access;

static int g_failed = 0, g_checks = 0;
#define CHECK(c)                                                  \
    do {                                                          \
        ++g_checks;                                               \
        if (!(c)) {                                               \
            ++g_failed;                                           \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);      \
        }                                                         \
    } while (0)

namespace {

struct Module {
    std::vector<uint32_t> w{0x07230203u, 0x00010500u, 0, 100, 0};
    Module& op(uint32_t code, std::initializer_list<uint32_t> args) {
        w.push_back(static_cast<uint32_t>(args.size() + 1) << 16 | code);
        w.insert(w.end(), args);
        return *this;
    }
};

// Pointer types 10 + storage class: Output 3, Private 6, Function 7, StorageBuffer 12, PhysicalStorageBuffer 5349.
Module with_types() {
    Module m;
    for (const uint32_t sc : {3u, 6u, 7u, 12u}) m.op(32, {10 + sc, sc, 1});
    m.op(32, {30, 5349, 1});
    return m;
}

}  // namespace

int main() {
    // --- what a shader does
    CHECK(access_of({}) == kAll);
    CHECK(access_of(Module{}.op(17, {1}).w) == kLooked);
    CHECK(access_of(with_types().op(59, {13, 50, 3}).op(62, {50, 9}).w) == kLooked);  // its own output
    CHECK(access_of(with_types().op(59, {17, 50, 7}).op(65, {17, 51, 50, 8}).op(62, {51, 9}).w) == kLooked);
    CHECK(access_of(with_types().op(120, {30, 50, 8}).op(61, {1, 51, 50}).w) == kLooked);  // reads through an address
    CHECK(access_of(with_types().op(120, {30, 50, 8}).op(62, {50, 9}).w) == (kLooked | kWritesMemory));
    CHECK(access_of(with_types().op(59, {22, 50, 12}).op(65, {22, 51, 50, 8}).op(62, {51, 9}).w) ==
          (kLooked | kWritesMemory));
    CHECK(access_of(with_types().op(62, {77, 9}).w) == (kLooked | kWritesMemory));  // a pointer from nowhere
    CHECK(access_of(with_types().op(234, {1, 50, 51, 2, 3, 4}).w) == (kLooked | kWritesMemory));  // OpAtomicIAdd
    CHECK(access_of(with_types().op(99, {50, 51, 52}).w) == (kLooked | kWritesMemory));           // OpImageWrite
    CHECK(access_of(with_types().op(60, {1, 50, 51, 52, 53}).w) == kAll);                         // OpImageTexelPointer
    for (const uint32_t op : {87u, 88u, 89u, 91u, 95u, 96u, 98u, 305u, 313u, 320u}) {
        CHECK(access_of(Module{}.op(op, {1, 50, 51, 52}).w) == (kLooked | kReadsImages));
    }
    CHECK(access_of(Module{}.op(103, {1, 50, 51, 52}).w) == kLooked);  // OpImageQuerySizeLod reads no texel
    {  // cut short, or a length of 0
        Module m = with_types();
        m.w.push_back(5u << 16 | 61);
        CHECK(access_of(m.w) == kAll);
        m = with_types();
        m.w.push_back(0);
        CHECK(access_of(m.w) == kAll);
    }
    if (g_failed == 0) std::printf("shader access: %d checks passed\n", g_checks);
    return g_failed == 0 ? 0 : 1;
}
