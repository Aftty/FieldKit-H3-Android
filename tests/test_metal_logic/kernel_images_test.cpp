// metal_runtime_kernel_images.hpp: the textures a kernel takes, by its AIR (MACHLATOR_GPU_DETAIL).
#include <cstdio>

#include "graphics/metal/metal_runtime_kernel_images.hpp"

using namespace machlator;
using gfx::metal::kernel_images;
using gfx::metal::air::AirParamMeta;

static int g_failed = 0, g_checks = 0;
#define CHECK(c)                                             \
    do {                                                     \
        ++g_checks;                                          \
        if (!(c)) {                                          \
            ++g_failed;                                      \
            std::printf("FAIL line %d: %s\n", __LINE__, #c); \
        }                                                    \
    } while (0)

static AirParamMeta param(const char* semantic, uint32_t at, uint32_t n = 1, const char* access = "") {
    AirParamMeta p;
    p.semantic = semantic;
    p.location_idx = at;
    p.location_count = n;
    p.access = access;
    return p;
}

int main() {
    using Image = perf::DetailImage;
    const auto k = kernel_images({param("air.buffer", 0), param("air.texture", 3, 1, "air.sample"), param("air.texture", 4, 2, "air.write"),
                                  param("air.sampler", 0), param("air.texture", 9, 1, "air.read_write"), param("air.texture", 10, 1, "air.read")}, 128);
    CHECK(!k.in_table && k.args.size() == 5);
    CHECK(k.args[0].index == 3 && k.args[0].access == Image::kRead);
    CHECK(k.args[1].index == 4 && k.args[1].access == Image::kWrite && k.args[2].index == 5 && k.args[2].access == Image::kWrite);
    CHECK(k.args[3].index == 9 && k.args[3].access == Image::kReadWrite && k.args[4].access == Image::kRead);
    // One it does not use, and places there are not: an array over the end, one that has no place.
    auto idle = param("air.texture", 1, 1, "air.read");
    idle.unused = true;
    CHECK(kernel_images({idle}, 128).args.empty());
    CHECK(kernel_images({param("air.texture", 126, 5, "air.read")}, 128).args.size() == 2);
    CHECK(kernel_images({param("air.texture", UINT32_MAX, 1, "air.read")}, 128).args.empty());
    // In an argument buffer, also inside a struct of it.
    AirParamMeta table = param("air.indirect_buffer", 2), nested = table, plain = table;
    AirParamMeta::StructMember tex, inner, number;
    tex.kind = "air.texture";
    inner.members = {number, tex};
    table.struct_members = {number, tex};
    nested.struct_members = {number, inner};
    plain.struct_members = {number};
    CHECK(kernel_images({table}, 128).in_table && kernel_images({nested}, 128).in_table && !kernel_images({plain}, 128).in_table);
    AirParamMeta listed = param("air.indirect_buffer", 2);
    listed.arg_members.resize(2);
    CHECK(!kernel_images({listed}, 128).in_table);
    listed.arg_members[1].kind = "air.texture";
    CHECK(kernel_images({listed}, 128).in_table);
    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAIL" : "ok", g_checks, g_failed);
    return g_failed != 0;
}
