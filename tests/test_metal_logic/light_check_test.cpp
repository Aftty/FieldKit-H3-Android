// LightCheck: at which target of a frame the dark places of the finished picture begin.
#include <cstdio>
#include <cstring>

#include "graphics/metal/metal_runtime_light_check.hpp"
using machlator::gfx::metal::LightCheck;

static int g_bad = 0;
static void expect(const std::string& have, const char* want) {
    if (have != want) {
        ++g_bad;
        std::printf("FAIL\n  have %s\n  want %s\n", have.c_str(), want);
    }
}
static LightCheck::Set target(char kind, uint32_t pass, uint32_t slot, int fmt, uint32_t w, uint32_t h, uint32_t channels, const char* by, float dark, float rest) {
    LightCheck::Set s;
    s.kind = kind, s.pass = pass, s.slot = slot, s.format = fmt, s.w = w, s.h = h, s.channels = channels, s.by = by;
    for (uint32_t i = 0; i < LightCheck::kSamples; ++i) s.light[i] = i % 16 < 4 ? dark : rest;  // the left quarter
    return s;
}

int main() {
    std::vector<LightCheck::Set> f;
    expect(LightCheck::lines(f, 7, 2).at(0), "stage=render check=light frame=7 picture=none sets=0 late=2");
    f.push_back(target('r', 1, 0, 126, 2048, 2048, 1, "shadow", 1, 0.5f));            // another shape
    f.push_back(target('r', 2, 0, 43, 1920, 1080, 4, "surface", 0.25f, 0.5f));
    f.push_back(target('r', 2, 1, 83, 1920, 1080, 2, "surface", 0, 1));               // normals: no light in them
    f.push_back(target('c', 3, 0, 9, 960, 540, 1, "occlusion", 0.75f, 0.75f));
    f.push_back(target('c', 4, 0, 97, 1920, 1080, 4, "light", 0.001f, 2));
    f.back().light[100] = NAN;
    f.push_back(target('r', 5, 0, 122, 240, 135, 3, "bloom", 0, 1));                  // an eighth as wide
    f.push_back(target('r', 6, 0, 122, 1920, 1080, 3, "temporal", 0.001f, 2));
    f.back().light[100] = NAN;
    f.push_back(target('r', 7, 0, 44, 1920, 1080, 4, "curve", 0.01f, 0.75f));
    f.back().light[100] = 0;
    f.push_back(target('r', 8, 0, 44, 960, 540, 4, "after", 0.5f, 0.5f));             // smaller than the picture: not the finished one
    const auto l = LightCheck::lines(f, 3385, 0);
    expect(l.at(0), "stage=render check=light frame=3385 picture=1920x1080 last=r7.0 dark=65/256 median=0.75 bad_first=c4.0 bad_sets=2 sets=9 listed=6/6 late=0");
    std::string all;
    for (size_t i = 1; i < l.size(); ++i) {
        const std::string head = "stage=render check=light_pass part=" + std::to_string(i) + "/" + std::to_string(l.size() - 1) + " frame=3385 list=";
        expect(l[i].substr(0, head.size()), head.c_str());
        all += (all.empty() ? "" : ",") + l[i].substr(head.size());
    }
    expect(all, "r2.0/43/1920x1080/0.254/0.5/0/surface,c3.0/9/960x540/0.75/0.75/0/occlusion,c4.0/97/1920x1080/0.001/2/1/light,"
                "r6.0/122/1920x1080/0.001/2/1/temporal,r7.0/44/1920x1080/0.00985/0.75/0/curve,r8.0/44/960x540/0.5/0.5/0/after");
    // Long names and many targets: every line fits, what is left out is counted.
    f.clear();
    for (uint32_t i = 0; i < 90; ++i) f.push_back(target('r', 1000 + i, 7, 122, 1920, 1080, 3, "a_name_of_twenty_four_ch", -0.000123456f, 12345.678f));
    const auto many = LightCheck::lines(f, 123456789012ull, 3);
    expect(many.at(0), "stage=render check=light frame=123456789012 picture=1920x1080 last=r1089.7 dark=64/256 median=1.23e+04 bad_first=none bad_sets=0 sets=90 listed=48/90 late=3");
    size_t items = 0;
    for (const std::string& x : many) {
        if (x.size() > 256) expect(x, "at most 256 bytes");
        for (char c : x) items += c == ',';
    }
    if (items + many.size() - 1 != 48) expect(std::to_string(items + many.size() - 1), "48 targets");
    if (many.back().find("r1089.7/") == std::string::npos) expect(many.back(), "the finished picture is among them");
    const float inf[4] = {0, INFINITY, 0, 1}, red[4] = {1, 0, 0, 1};
    if (std::isfinite(LightCheck::luminance(inf, 4)) || std::fabs(LightCheck::luminance(red, 3) - 0.2126f) > 1e-6f || LightCheck::luminance(red, 1) != 1) {
        ++g_bad;
        std::printf("FAIL luminance\n");
    }
    std::printf("light check: %s\n", g_bad ? "FAILED" : "PASSED");
    return g_bad != 0;
}
