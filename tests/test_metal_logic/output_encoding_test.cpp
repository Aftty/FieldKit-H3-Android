// output_encoding: every kind of layer on every kind of swapchain, and what that does to a mid grey.
#include <cmath>
#include <cstdio>

#include "graphics/metal/metal_runtime_output_encoding.hpp"
using namespace machlator::gfx::metal;

static double encode(double c) { return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1 / 2.4) - 0.055; }

int main() {
    using E = OutputEncoding;
    static const struct {
        const char* what;
        OutputFrame frame;
        bool hdr, srgb_swapchain;
        E want;
    } kCases[] = {
        {"8-bit, encoded by the game", {}, false, false, E::AsIs},
        {"8-bit sRGB format", {true, false, false}, false, false, E::Srgb},
        {"8-bit sRGB format, sRGB swapchain", {true, false, false}, false, true, E::AsIs},
        {"float, linear, SDR screen", {false, true, false}, false, false, E::Srgb},
        {"float, linear, sRGB swapchain", {false, true, false}, false, true, E::AsIs},
        {"float, linear, HDR10", {false, true, false}, true, false, E::Pq},
        {"PQ, HDR10", {false, false, true}, true, false, E::AsIs},
        {"PQ, SDR screen", {false, false, true}, false, false, E::PqToSdr},
    };
    int bad = 0;
    for (const auto& c : kCases) {
        const E have = output_encoding(c.frame, c.hdr, c.srgb_swapchain);
        if (have == c.want) continue;
        ++bad;
        std::printf("FAIL %s: %s, not %s\n", c.what, output_encoding_name(have), output_encoding_name(c.want));
    }
    // Mid grey (sRGB 0.5) rendered as linear 0.214: the swapchain has to end up with 0.5 again.
    const double linear = 0.2140411;
    const double shown = output_encoding({false, true, false}, false, false) == E::Srgb ? encode(linear) : linear;
    if (std::fabs(shown - 0.5) > 0.001) {
        ++bad;
        std::printf("FAIL mid grey of a linear layer is shown as %.3f\n", shown);
    }
    std::printf(bad ? "output encoding: FAILED\n" : "output encoding: ok\n");
    return bad != 0;
}
