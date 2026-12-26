// metal_runtime_lanes.hpp: which shaders cannot tell how many threads run together (MACHLATOR_FREE_WAVES).
#include <cstdio>
#include <initializer_list>
#include <vector>

#include "graphics/metal/metal_runtime_lanes.hpp"

using namespace machlator::gfx::metal::lanes;

static int g_failed = 0, g_checks = 0;
#define CHECK(c)                                             \
    do {                                                     \
        ++g_checks;                                          \
        if (!(c)) {                                          \
            ++g_failed;                                      \
            std::printf("FAIL line %d: %s\n", __LINE__, #c); \
        }                                                    \
    } while (0)

namespace {

struct Module {
    std::vector<uint32_t> w{0x07230203u, 0x00010500u, 0, 100, 0};
    Module() { op(17, {1}); }  // Shader
    Module& op(uint32_t code, std::initializer_list<uint32_t> args) {
        w.push_back(static_cast<uint32_t>(args.size() + 1) << 16 | code);
        w.insert(w.end(), args);
        return *this;
    }
};

}  // namespace

int main() {
    CHECK(lanes_of(std::vector<uint32_t>{}) == kBound);
    CHECK(lanes_of(Module{}.w) == kFree);
    {
        auto swapped = Module{}.w;
        swapped[0] = 0x03022307u;
        CHECK(lanes_of(swapped) == kBound);
        auto cut = Module{}.op(43, {1, 20, 2}).w;
        cut.pop_back();
        CHECK(lanes_of(cut) == kBound);
        auto endless = Module{}.w;
        endless.push_back(17);  // no words
        CHECK(lanes_of(endless) == kBound);
    }
    // --- capabilities, declared or used
    for (const uint32_t c : {18u, 61u, 62u, 63u, 64u, 65u, 66u, 67u, 68u, 4423u, 4431u, 5297u, 6026u, 6400u}) CHECK(lanes_of(Module{}.op(17, {c}).w) == kBound);
    for (const uint32_t c : {0u, 9u, 22u, 25u, 40u, 50u, 56u, 5347u, 5301u}) CHECK(lanes_of(Module{}.op(17, {c}).w) == kFree);
    // --- instructions
    for (const uint32_t o : {259u, 262u, 333u, 339u, 349u, 366u, 4421u, 4428u, 4432u}) CHECK(lanes_of(Module{}.op(o, {1, 2, 3, 4}).w) == kBound);
    for (const uint32_t o : {207u, 208u, 234u, 98u, 99u, 332u, 367u}) CHECK(lanes_of(Module{}.op(o, {1, 2, 3, 4}).w) == kFree);  // derivatives, atomics, images
    // --- built-in values: SubgroupSize .. SubgroupLocalInvocationId and the masks; not the others, nor a location of that number
    for (const uint32_t b : {36u, 38u, 40u, 41u, 4416u, 4420u}) {
        CHECK(lanes_of(Module{}.op(71, {5, 11, b}).w) == kBound);
        CHECK(lanes_of(Module{}.op(72, {5, 0, 11, b}).w) == kBound);
        CHECK(lanes_of(Module{}.op(71, {5, 30, b}).w) == kFree);
    }
    for (const uint32_t b : {15u, 24u, 25u, 26u, 27u, 28u, 29u, 35u, 42u, 43u}) CHECK(lanes_of(Module{}.op(71, {5, 11, b}).w) == kFree);
    // --- barriers: of a thread group, of a subgroup, of a scope that is no plain constant
    const auto barrier = [](uint32_t execution, uint32_t memory) {
        return lanes_of(Module{}.op(43, {1, 20, 2}).op(43, {1, 21, 3}).op(43, {1, 22, 264}).op(50, {1, 23, 2}).op(224, {execution, memory, 22}).w);
    };
    CHECK(barrier(20, 20) == kFree);
    CHECK(barrier(21, 20) == kBound);
    CHECK(barrier(20, 21) == kBound);
    CHECK(barrier(20, 23) == kBound);
    CHECK(lanes_of(Module{}.op(43, {1, 21, 3}).op(225, {21, 21}).w) == kBound);
    CHECK(lanes_of(Module{}.op(43, {1, 20, 1}).op(225, {20, 20}).w) == kFree);
    CHECK(lanes_of(Module{}.op(43, {1, 21, 3}).w) == kFree);  // the number three alone is nothing
    // --- how it stands in the function index beside the kernel's kind
    for (uint8_t kind = 0; kind <= kKindBits; ++kind) {
        for (const Lanes l : {kNotLooked, kFree, kBound}) {
            CHECK(kind_of(packed(kind, l)) == kind && lanes_of(packed(kind, l)) == l);
        }
        CHECK(packed(kind, kNotLooked) == kind);  // an index of before reads the same
    }
    CHECK(lanes_of(packed(5, kFree | 0x80)) == kFree);
    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAIL" : "ok", g_checks, g_failed);
    return g_failed != 0;
}
