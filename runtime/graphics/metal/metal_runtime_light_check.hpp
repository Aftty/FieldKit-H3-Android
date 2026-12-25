// Where in a frame the picture gets dark: the pixels that are nearly black in the finished picture, looked up in every target
// the frame drew before it. No Vulkan or Metal here (tests/test_metal_logic/light_check_test.cpp).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace machlator::gfx::metal {

struct LightCheck {
    static constexpr uint32_t kSamples = 256;  // 16 x 16 places of the picture, the same in every target
    static constexpr float kDark = 8.f / 255;  // the finished picture holds encoded values: 3 % of the way to white
    static constexpr size_t kListed = 48, kListedEnd = 20, kLineBytes = 250;  // of more, the first 28 and the last 20

    // One target after a pass drew to it.
    struct Set {
        char kind = 'r';  // 'r' render pass, 'c' compute encoder, 's' what the pass that fills the screen reads
        uint32_t pass = 0, slot = 0;
        int format = 0;  // VkFormat
        uint32_t w = 0, h = 0, channels = 0;
        std::string by;  // the function, one word
        std::array<float, kSamples> light{};  // luminance, or the one channel there is; NaN: not a number or infinite in any channel
        std::string name() const { return kind + std::to_string(pass) + "." + std::to_string(slot); }
    };

    static float luminance(const float* c, uint32_t channels) {
        for (uint32_t i = 0; i < channels; ++i) {
            if (!std::isfinite(c[i])) return NAN;
        }
        return channels >= 3 ? 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2] : c[0];
    }

    // The lines for one frame, its targets in the order the GPU filled them. "stage=render check=light" says how much of the
    // finished picture is dark and where the first number that is none appeared; "check=light_pass" lists the targets as
    //   <r|c|s><pass>.<slot>/<VkFormat>/<w>x<h>/<mean at the dark places>/<mean elsewhere>/<places without a number>/<function>
    static std::vector<std::string> lines(const std::vector<Set>& sets, uint64_t frame, uint32_t late) {
        std::vector<std::string> out;
        uint64_t area = 0;
        for (const Set& s : sets) {
            if (s.channels >= 3) area = std::max(area, uint64_t{s.w} * s.h);
        }
        const Set* last = nullptr;  // the finished picture: the last colour target of the largest size
        for (const Set& s : sets) {
            if (s.channels >= 3 && uint64_t{s.w} * s.h == area) last = &s;
        }
        char text[kLineBytes + 1];
        const unsigned long long f = frame;
        if (!last) {
            std::snprintf(text, sizeof(text), "stage=render check=light frame=%llu picture=none sets=%zu late=%u", f, sets.size(), late);
            out.emplace_back(text);
            return out;
        }
        std::array<bool, kSamples> dark{};
        uint32_t n_dark = 0;
        std::vector<float> values;
        for (uint32_t i = 0; i < kSamples; ++i) {
            dark[i] = !(last->light[i] >= kDark);  // no number counts as dark
            n_dark += dark[i];
            if (std::isfinite(last->light[i])) values.push_back(last->light[i]);
        }
        std::sort(values.begin(), values.end());
        std::vector<std::string> items;
        std::string bad_first = "none";
        uint32_t bad_sets = 0;
        for (const Set& s : sets) {
            // The same view of the scene: its shape within 5 %, at least a quarter as wide. Two channels: normals, motion.
            const double shape = double(s.w) * last->h / (double(s.h) * last->w);
            double sum[2] = {0, 0};
            uint32_t n[2] = {0, 0}, bad = 0;
            for (uint32_t i = 0; i < kSamples; ++i) {
                if (!std::isfinite(s.light[i])) {
                    ++bad;
                    continue;
                }
                sum[dark[i]] += s.light[i];
                ++n[dark[i]];
            }
            if (bad) {
                ++bad_sets;
                if (bad_first == "none") bad_first = s.name();
            }
            if (s.channels == 2 || std::fabs(shape - 1) > 0.05 || s.w * 4 < last->w) continue;
            const auto mean = [&](int k) {
                char b[24];
                if (n[k] == 0) return std::string("-");
                std::snprintf(b, sizeof(b), "%.3g", sum[k] / n[k]);
                return std::string(b);
            };
            items.push_back(s.name() + "/" + std::to_string(s.format) + "/" + std::to_string(s.w) + "x" + std::to_string(s.h) + "/" + mean(1) + "/" +
                            mean(0) + "/" + std::to_string(bad) + "/" + s.by.substr(0, 24));
        }
        const size_t fit = items.size();
        if (fit > kListed) items.erase(items.begin() + (kListed - kListedEnd), items.end() - kListedEnd);
        std::snprintf(text, sizeof(text), "stage=render check=light frame=%llu picture=%ux%u last=%s dark=%u/%u median=%.3g bad_first=%s bad_sets=%u "
                      "sets=%zu listed=%zu/%zu late=%u", f, last->w, last->h, last->name().c_str(), n_dark, kSamples,
                      values.empty() ? -1.0 : double(values[values.size() / 2]), bad_first.c_str(), bad_sets, sets.size(), items.size(), fit, late);
        out.emplace_back(text);
        constexpr size_t kHead = 80;  // "stage=render check=light_pass part=../.. frame=.. list="
        std::vector<std::string> lists;
        for (const std::string& item : items) {
            if (lists.empty() || lists.back().size() + 1 + item.size() > kLineBytes - kHead) lists.emplace_back(item);
            else lists.back() += "," + item;
        }
        for (size_t i = 0; i < lists.size(); ++i) {
            out.push_back("stage=render check=light_pass part=" + std::to_string(i + 1) + "/" + std::to_string(lists.size()) + " frame=" + std::to_string(f) +
                          " list=" + lists[i]);
        }
        return out;
    }
};

}  // namespace machlator::gfx::metal
