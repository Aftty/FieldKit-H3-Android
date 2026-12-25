#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

#include "graphics/metal/texture_block.hpp"
using machlator::gfx::metal::TextureBlock;
#include "graphics/metal/metal_runtime_upload_pitch.inl"

struct Region {
    uint64_t bufferOffset;
    uint32_t bufferRowLength, bufferImageHeight;
    struct { int32_t z; } imageOffset;
    struct { uint32_t depth; } imageExtent;
};

int main() {
    static_assert(UploadPitch::inside(128, 2, 16, 16));
    static_assert(UploadPitch::inside(1, 5, 0, 1));
    static_assert(!UploadPitch::inside(128, 2, 16, 17));
    static_assert(!UploadPitch::inside(128, 2, UINT64_MAX, 2));
    static_assert(!UploadPitch::inside(128, 32, 0, 1));
    UploadPitch pitch{};
    Region r{};
    // BC7: 7x5 texels, 2x2 blocks. The last row has no trailing padding.
    assert(pitch.plan(7, 5, 1, 4, 16, 256, 0));
    assert(pitch.packed == 64 && pitch.span == 288);
    std::vector<uint8_t> src(pitch.span, 99), dst(pitch.packed);
    std::memset(src.data(), 1, 32);
    std::memset(src.data() + 256, 2, 32);
    pitch.stage(dst.data(), src.data());
    for (unsigned i = 0; i < dst.size(); ++i) assert(dst[i] == (i < 32 ? 1 : 2));
    r.bufferOffset = 16;
    assert(!pitch.describe(r, 303, 4, 16, 16));
    assert(pitch.describe(r, 304, 4, 16, 16));
    assert(r.bufferRowLength == 64 && r.bufferImageHeight == 0);
    r.bufferOffset = UINT64_MAX - 15;
    assert(!pitch.describe(r, UINT64_MAX, 4, 16, 16));

    // A CPU row stride in bytes may not be representable as a Vulkan row length.
    assert(pitch.plan(3, 2, 2, 1, 4, 13, 32));
    assert(pitch.packed == 48 && pitch.span == 57);
    src.resize(pitch.span);
    dst.resize(pitch.packed);
    for (unsigned i = 0; i < src.size(); ++i) src[i] = i;
    pitch.stage(dst.data(), src.data());
    for (unsigned i = 0; i < dst.size(); ++i) assert(dst[i] == (i / 24) * 32 + (i / 12 % 2) * 13 + i % 12);
    r.bufferOffset = 0;
    assert(!pitch.describe(r, 57, 1, 4, 4));

    // Metal 3D slice pitch 256, 96 bytes per row: don't use Vulkan's implicit 192.
    assert(pitch.plan(20, 2, 3, 1, 4, 96, 256));
    r.bufferOffset = 32;
    r.imageOffset.z = 2;
    r.imageExtent.depth = 3;
    assert(pitch.span == 688 && pitch.packed == 480);
    assert(pitch.describe(r, 720, 1, 4, 4));
    assert(r.bufferRowLength == 24 && r.bufferImageHeight == 0);
    int emitted = 0;
    pitch.record(r, [&](const Region& p) {
        assert(p.bufferOffset == 32u + emitted * 256u && p.imageOffset.z == 2 + emitted);
        assert(p.imageExtent.depth == 1 && p.bufferRowLength == 24);
        ++emitted;
    });
    assert(emitted == 3);

    // Integral pitch, including slice padding: a single transfer.
    assert(pitch.plan(20, 2, 3, 1, 4, 96, 288));
    assert(pitch.describe(r, 784, 1, 4, 4));
    emitted = 0;
    pitch.record(r, [&](const Region& p) {
        assert(p.imageExtent.depth == 3 && p.bufferImageHeight == 3);
        ++emitted;
    });
    assert(emitted == 1);

    // Tiny mip, zero pitches, fully packed.
    assert(pitch.plan(1, 2, 1, 4, 8, 0, 0) && pitch.packed == 8 && pitch.span == 8);
    pitch.stage(dst.data(), src.data());
    assert(std::memcmp(dst.data(), src.data(), 8) == 0);
    assert(!pitch.plan(5, 5, 1, 4, 16, 16, 0));  // short row
    assert(!pitch.plan(8, 8, 2, 4, 8, 32, 47));  // short slice
    assert(!pitch.plan(8, 8, 2, 4, 8, 32, UINT64_MAX));
    assert(!pitch.plan(UINT64_MAX, 1, 1, 4, 16, 16, 0));

    // A 1024-wide ASTC 8x6 mip really has 2048 bytes per block row. Its
    // 11 mip levels include both non-divisible edges and single blocks.
    constexpr TextureBlock astc{8, 6};
    r = {};
    for (uint32_t n = 1024; n; n >>= 1) {
        const uint32_t row = ((n + 7) / 8) * 16;
        assert(pitch.plan(n, n, 1, astc, 16, row, 0));
        assert(pitch.row_bytes == row && pitch.rows == (n + 5) / 6);
        assert(pitch.packed == row * ((n + 5) / 6) && pitch.packed == pitch.span);
        assert(pitch.describe(r, pitch.span, astc, 16, 16));
        assert(r.bufferRowLength == (n > 6 ? row / 16 * 8 : 0));
        assert(!pitch.describe(r, pitch.span - 1, astc, 16, 16));
        assert(!pitch.plan(n, n, 1, astc, 16, row - 1, 0));
    }
    assert(!pitch.plan(1024, 1024, 1, 1, 4, 2048, 0)); // old fallback rejected this row
    assert(pitch.plan(17, 13, 2, astc, 16, 64, 256));
    assert(pitch.span == 432 && pitch.packed == 288);
    assert(pitch.describe(r, 432, astc, 16, 16));
    assert(r.bufferRowLength == 32 && r.bufferImageHeight == 24);
    assert(!pitch.plan(8, 6, 1, {8, 0}, 16, 16, 0));
    assert(!pitch.plan(8, 6, 1, {0, 6}, 16, 16, 0));
}
