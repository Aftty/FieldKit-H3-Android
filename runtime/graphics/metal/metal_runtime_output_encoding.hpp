// How the game's finished frame gets into the swapchain: the values it holds and the values the screen takes.
// No Vulkan or Metal here (tests/test_metal_logic/output_encoding_test.cpp).
#pragma once
#include <cstdint>

namespace machlator::gfx::metal {

// The numbers are present_copy.frag's `srgb`.
enum class OutputEncoding : uint8_t { AsIs = 0, Srgb = 1, Pq = 2, PqToSdr = 3 };

struct OutputFrame {
    bool srgb_format = false;   // the drawable's pixel format is an sRGB one: a shader reads linear values
    bool linear_space = false;  // the layer's colour space is a linear one: the drawable holds linear values
    bool pq_space = false;      // ... a PQ one
};

// CoreAnimation goes by the layer's colour space. A frame of linear values (RGBA16Float, extended linear sRGB: what games
// render for EDR, also on a screen without any) shown as it is comes out dark, its shadows black: sRGB 0.5 is 0.21 there.
constexpr OutputEncoding output_encoding(const OutputFrame& f, bool hdr_swapchain, bool srgb_swapchain) {
    if (f.pq_space) return hdr_swapchain ? OutputEncoding::AsIs : OutputEncoding::PqToSdr;
    if (hdr_swapchain) return OutputEncoding::Pq;
    return (f.srgb_format || f.linear_space) && !srgb_swapchain ? OutputEncoding::Srgb : OutputEncoding::AsIs;
}

constexpr const char* output_encoding_name(OutputEncoding e) {
    switch (e) {
        case OutputEncoding::Srgb: return "srgb";
        case OutputEncoding::Pq: return "pq";
        case OutputEncoding::PqToSdr: return "pq_to_sdr";
        default: return "none";
    }
}

}  // namespace machlator::gfx::metal
