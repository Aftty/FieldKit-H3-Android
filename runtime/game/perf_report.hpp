#pragma once

// The frames of a window as "stage=performance check=..." lines: how fast they come, what the processors do meanwhile and what
// the runtime itself makes the game wait for. Two readings of the totals (perf::Facts) make a window; every number is measured,
// and one that is not known says "unsupported", never 0.
//
// Text only, no other part of the runtime: tests/test_hitman runs it on a PC. startup_watch.cpp takes the readings.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../core/frame_times.hpp"
#include "../core/gpu_detail.hpp"
#include "../core/gpu_units.hpp"
#include "../core/startup_trace.hpp"

namespace machlator::game {

struct PerfSample {
    perf::Facts f;
    perf::Counts game, shown;     // times between the game's frames / between the presents
    uint64_t process_cpu_ns = 0;  // CPU time of the whole process, 0 = not known
};

// Samples come from the existing once-a-second pressure monitor. A low
// reading and a slow commit in the same window need not be simultaneous.
struct WindowMemory {
    uint64_t samples = 0, available_min = UINT64_MAX, rss_max = 0, swap_max = 0, trims = 0;
    bool has_swap = false;
    void add(uint64_t total, uint64_t available, uint64_t rss, uint64_t swap, bool swap_read) {
        ++samples;
        if (total && available <= total) available_min = std::min(available_min, available);
        rss_max = std::max(rss_max, rss);
        if (swap_read) {
            swap_max = std::max(swap_max, swap);
            has_swap = true;
        }
    }
};

// What a window has besides the two readings.
struct PerfExtra {
    std::string top_thread;      // the busiest thread, "" = not known (a word: trace::token)
    double top_thread_pct = -1;  // its share of one core
    perf::SceneSizes::Top scene;
    WindowMemory memory;
    perf::GpuReport gpu;  // measured frames of the window (MACHLATOR_GPU_PASS_CHECK)
};

// "key=value" words after a first one.
class PerfLine {
public:
    explicit PerfLine(const char* check) : text_(std::string("stage=performance check=") + check) {}
    PerfLine& word(const char* key, const std::string& v) {
        text_ += ' ';
        text_ += key;
        text_ += '=';
        text_ += v;
        return *this;
    }
    // Negative and NaN = not known.
    PerfLine& num(const char* key, double v, int decimals = 1) {
        if (!(v >= 0) || v > 1e15) return word(key, "unsupported");
        char b[48];
        std::snprintf(b, sizeof(b), "%.*f", decimals, v);
        return word(key, b);
    }
    PerfLine& count(const char* key, uint64_t v) { return word(key, std::to_string(v)); }
    // "0x0" would read as a size.
    PerfLine& size(const char* key, uint32_t w, uint32_t h) {
        return word(key, w && h ? std::to_string(w) + "x" + std::to_string(h) : std::string("unsupported"));
    }
    const std::string& text() const { return text_; }

private:
    std::string text_;
};

inline std::string upscale_inputs(uint32_t bits) {
    static constexpr struct {
        uint32_t bit;
        const char* name;
    } kNames[] = {{perf::kUpscaleDepth, "depth"},       {perf::kUpscaleMotion, "motion"},
                  {perf::kUpscaleReactive, "reactive"}, {perf::kUpscaleExposure, "exposure"},
                  {perf::kUpscaleAutoExposure, "auto_exp"}, {perf::kUpscaleDepthReversed, "rev_z"},
                  {perf::kUpscaleJitter, "jitter"}};
    std::string out;
    for (const auto& n : kNames) {
        if (!(bits & n.bit)) continue;
        if (!out.empty()) out += '+';
        out += n.name;
    }
    return out.empty() ? "none" : out;
}

inline const char* upscaler_name(uint32_t impl) {
    switch (impl) {
        case 0: return "basic_taau";
        case 1: return "sgsr2";
        case 2: return "fsr3.1";
        case 3: return "fsr4";
        case 5: return "fsr4_lite";
        case 6: return "fsr4_lite_npu";
        default: return "other";
    }
}

inline const char* thermal_name(int status) {
    static constexpr const char* kNames[] = {"none", "light", "moderate", "severe", "critical", "emergency", "shutdown"};
    return status >= 0 && status < 7 ? kNames[status] : "unsupported";
}

// Does a function's name say that it smooths edges over time or space? A game names its own functions, so "none" in the line
// means that no such name was seen, not that there is no such pass.
inline bool smoothing_name(std::string_view name) {
    std::string low(name);
    for (char& c : low) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    for (const char* w : {"taa", "temporal", "antialias", "anti_alias", "history", "fxaa", "smaa", "reproject", "mlaa", "cmaa"}) {
        if (low.find(w) != std::string::npos) return true;
    }
    return false;
}

// The post-processing of one frame by the names of its functions, over as many lines as it takes (at most `max_lines`).
// "c." marks a kernel, "*3" a pass three times in a row.
inline std::vector<std::string> pass_lines(const std::vector<perf::PicturePass>& passes, uint64_t frame, size_t max_lines = 4) {
    std::vector<std::string> out;
    if (passes.empty()) return out;
    std::string smoothing = "none";
    std::vector<std::string> lists(1);
    size_t shown = 0;
    for (const perf::PicturePass& p : passes) {
        const std::string name = trace::token(p.name, 40, true);
        if (smoothing == "none" && smoothing_name(p.name)) smoothing = name;
        std::string item = (p.kind == 'c' ? "c." : "") + name;
        if (p.n > 1) item += "*" + std::to_string(p.n);
        if (!lists.back().empty() && lists.back().size() + 1 + item.size() > 120) {
            if (lists.size() == max_lines) continue;  // the search for a smoothing name goes on
            lists.emplace_back();
        }
        lists.back() += (lists.back().empty() ? "" : ",") + item;
        ++shown;
    }
    for (size_t i = 0; i < lists.size(); ++i) {
        out.push_back("stage=graphics check=passes part=" + std::to_string(i + 1) + "/" + std::to_string(lists.size()) + " frame=" +
                      std::to_string(frame) + " smoothing=" + smoothing + " listed=" + std::to_string(shown) + "/" +
                      std::to_string(passes.size()) + " names=" + lists[i]);
    }
    return out;
}

// Where the measured frames' GPU time went: a line of the classes in ms a frame (left out: those without a unit), then the
// longest units, `top` of them. Nothing while the check is off.
inline std::vector<std::string> gpu_pass_lines(const char* span, const perf::GpuReport& g, size_t top = 8) {
    std::vector<std::string> out;
    using State = perf::GpuReport::State;
    if (g.state == State::kOff) return out;
    PerfLine l("gpu_pass");
    l.word("span", span);
    if (g.state == State::kUnsupported) {
        out.push_back(l.word("basis", "unsupported").text());
        return out;
    }
    l.word("basis", "timestamps").count("every", g.every).count("frames", g.frames);
    if (g.frames == 0) {
        out.push_back(l.text());
        return out;
    }
    const double n = static_cast<double>(g.frames) * 1e6;
    l.num("span_ms", g.span_ns / n, 2);
    for (size_t i = 0; i < static_cast<size_t>(perf::GpuClass::kCount); ++i) {
        if (!g.class_n[i]) continue;
        if (l.text().size() > 200) {  // a line has room for 256 characters
            out.push_back(l.text());
            l = PerfLine("gpu_pass");
            l.word("span", span).word("part", "2");
        }
        l.num(perf::kGpuClassNames[i], g.class_ns[i] / n, 2);
    }
    l.num("between", (g.gap_ns + g.cut_ns + g.outside_ns) / n, 2);
    out.push_back(l.text());
    for (size_t i = 0; i < std::min(top, g.top.size()); ++i) {
        const perf::GpuReport::Top& t = g.top[i];
        const double times = static_cast<double>(t.n);
        PerfLine u("gpu_pass");
        u.word("span", span).word("top", std::to_string(i + 1)).word("class", perf::kGpuClassNames[static_cast<size_t>(t.unit.cls)]);
        u.num("ms", t.ns / n, 2).num("times", times / static_cast<double>(g.frames)).size("size", t.unit.w, t.unit.h);
        if (t.unit.kind == perf::UnitKind::kPass) u.count("colours", t.unit.colours).word("depth", t.unit.depth ? "1" : "0");
        u.num("draws", static_cast<double>(t.unit.draws) / times, 0);
        const bool shader = t.unit.kind == perf::UnitKind::kPass || t.unit.kind == perf::UnitKind::kDispatch;
        char id[16];
        std::snprintf(id, sizeof(id), "%s", shader ? "many" : "none");
        if (t.unit.id) std::snprintf(id, sizeof(id), "%012llx", static_cast<unsigned long long>(t.unit.id));
        out.push_back(u.word("id", id).text());
    }
    return out;
}

// ... and how much of it there is: the frames left out and why, and the compute encoders of the measured frames by what stood in
// front of them. Without timestamps nothing.
inline std::vector<std::string> gpu_sample_lines(const char* span, const perf::GpuReport& g) {
    std::vector<std::string> out;
    if (g.state != perf::GpuReport::State::kOn) return out;
    {
        // How many frames were left out of the sums, and what was lost.
        const auto lost = [&g](perf::GpuLoss w) { return g.lost[static_cast<size_t>(w)]; };
        PerfLine s("gpu_samples");
        s.word("span", span).count("every", g.every).count("frames", g.frames).count("partial", g.partial).count("flat", g.flat);
        s.count("late", lost(perf::GpuLoss::kLate)).count("units", lost(perf::GpuLoss::kUnits));
        s.count("slots", lost(perf::GpuLoss::kSlots)).count("unread", lost(perf::GpuLoss::kUnread));
        out.push_back(s.text());
    }
    if (g.frames == 0) return out;
    {
        // The compute encoders of the measured frames by what stood in front of them, each a frame.
        const auto per = [&g](uint64_t v) { return static_cast<double>(v) / static_cast<double>(g.frames); };
        PerfLine c("gpu_compute");
        c.word("span", span).count("frames", g.frames).num("encoders", per(g.encoders), 2).num("concurrent", per(g.concurrent), 2);
        c.num("dispatches", per(g.dispatches), 2);
        for (size_t i = 0; i < static_cast<size_t>(perf::GpuBefore::kCount); ++i) c.num(perf::kGpuBeforeNames[i], per(g.before[i]), 2);
        c.num("repeats", per(g.repeats), 2);
        out.push_back(c.text());
    }
    return out;
}

// What the dispatches of the measured frames are and where the vertices of their draws lie (MACHLATOR_GPU_DETAIL): a line of all of
// it, one for each of the `top` kinds with the most work, behind it the images they name. `g`: of the same frames. The time of a
// kind is that of its own dispatches (split), whatever other group size the same kernel has beside it.
inline std::vector<std::string> gpu_detail_lines(const char* span, const perf::GpuDetail& d, const perf::GpuReport& g, size_t top = 10) {
    std::vector<std::string> out;
    if (!d.on || g.state != perf::GpuReport::State::kOn || d.frames == 0) return out;
    const auto per = [&d](uint64_t v) { return static_cast<double>(v) / static_cast<double>(d.frames); };
    {
        PerfLine l("gpu_compute_detail");
        l.word("span", span).count("frames", d.frames).word("timing", d.split ? "split" : "shared");
        l.num("dispatches", per(d.dispatches), 2).count("kinds", d.rows.size()).count("left_out", d.left_out);
        out.push_back(l.text());
    }
    const auto box = [](const uint32_t (&v)[3]) {
        return std::to_string(v[0]) + "x" + std::to_string(v[1]) + "x" + std::to_string(v[2]);
    };
    for (size_t i = 0; i < std::min(top, d.rows.size()); ++i) {
        const perf::GpuDetail::Row& r = d.rows[i];
        const perf::DetailDispatch& k = r.last;
        char id[16];
        std::snprintf(id, sizeof(id), "%012llx", static_cast<unsigned long long>(k.id));
        PerfLine l("gpu_compute_detail");
        l.word("span", span).word("top", std::to_string(i + 1)).word("id", id).num("times", per(r.n), 2);
        l.num("ms", d.split && r.timed ? r.ns / 1e6 / static_cast<double>(d.frames) : -1, 2).word("group", box(k.group));
        l.word("threads", k.threads[0] ? box(k.threads) : std::string("indirect")).num("same", per(r.same), 2);
        l.word("waves", k.free_waves ? "driver" : "fixed").count("images", k.images.size()).word("tables", k.in_table ? "1" : "0");
        out.push_back(l.text());
        std::vector<std::string> lists;
        for (const perf::DetailImage& m : k.images) {
            static constexpr const char* kAccess[] = {"r", "w", "rw", "bound"};
            static constexpr const char* kPacked[] = {"unknown", "plain", "compressed"};
            std::string item = std::string(kAccess[m.access]) + "/" + std::to_string(m.w) + "x" + std::to_string(m.h) + "/" +
                               trace::token(m.format, 24, true) + "/m" + std::to_string(m.mip) + "+" + std::to_string(m.mips) + "/l" + std::to_string(m.layer) + "+" +
                               std::to_string(m.layers) + "/" +
                               (m.storage ? "s" : "") + (m.target ? "t" : "") + (!m.storage && !m.target ? "none" : "") + "/" +
                               kPacked[m.packed];
            if (lists.empty() || lists.back().size() + 1 + item.size() > 150) {
                if (lists.size() == 3) break;  // `images` says how many there are
                lists.emplace_back(std::move(item));
            } else {
                lists.back() += "," + item;
            }
        }
        for (size_t p = 0; p < lists.size(); ++p) {
            PerfLine m("gpu_compute_images");
            m.word("span", span).word("id", id).word("part", std::to_string(p + 1) + "/" + std::to_string(lists.size()));
            out.push_back(m.word("list", lists[p]).text());
        }
    }
    {
        PerfLine l("gpu_memory_access");
        l.word("span", span);
        const auto both = [](const uint64_t (&v)[2]) { return v[0] + v[1]; };
        const auto kverts = [&per](uint64_t v) { return per(v) / 1000.0; };
        l.num("draws", per(both(d.draws))).num("kverts", kverts(both(d.verts))).num("cached_kverts", kverts(both(d.cached_verts)));
        l.num("cached_index_kverts", kverts(both(d.cached_index_verts))).num("pulled_kverts", kverts(both(d.pulled_verts)));
        l.num("depth_kverts", kverts(d.verts[1])).num("depth_cached_kverts", kverts(d.cached_verts[1]));
        out.push_back(l.text());
    }
    return out;
}

// ... and what those lines cannot say, in lines of their own behind them: the kinds by time, then up to `sizeless` of the indirect
// ones that have no time, which are not left out for want of a size, then the largest (gpu_compute_row); how far the textures of each are known (gpu_compute_binds); who wrote what it
// reads, earlier in the frame (gpu_compute_sources); how many vertices come from large buffers (gpu_memory_large).
inline std::vector<std::string> gpu_compute_lines(const char* span, const perf::GpuDetail& d, const perf::GpuReport& g, size_t by_time = 8,
                                                  size_t sizeless = 4, size_t most = 16) {
    std::vector<std::string> out;
    if (!d.on || g.state != perf::GpuReport::State::kOn || d.frames == 0) return out;
    const auto per = [&d](uint64_t v) { return static_cast<double>(v) / static_cast<double>(d.frames); };
    const auto name = [](uint64_t id) {
        char b[16];
        std::snprintf(b, sizeof(b), "%012llx", static_cast<unsigned long long>(id));
        return std::string(b);
    };
    const auto box = [](const uint32_t (&v)[3]) {
        return std::to_string(v[0]) + "x" + std::to_string(v[1]) + "x" + std::to_string(v[2]);
    };
    using Row = perf::GpuDetail::Row;
    std::vector<const Row*> rows = d.by_time();
    double all_ns = 0;
    for (const Row* r : rows) all_ns += r->ns;
    if (rows.size() > by_time) rows.resize(by_time);
    const auto fill = [&rows](const std::vector<const Row*>& from, size_t to) {
        for (const Row* r : from) {
            if (rows.size() < to && std::find(rows.begin(), rows.end(), r) == rows.end()) rows.push_back(r);
        }
    };
    std::vector<const Row*> unsized, all;
    for (const Row& r : d.rows) {
        all.push_back(&r);
        if (r.indirect()) unsized.push_back(&r);
    }
    std::stable_sort(unsized.begin(), unsized.end(), [](const Row* x, const Row* y) { return x->n > y->n; });
    fill(unsized, std::min(rows.size() + sizeless, most));
    fill(all, most);
    for (size_t i = 0; i < rows.size(); ++i) {
        const Row& r = *rows[i];
        const perf::DetailDispatch& k = r.last;
        const std::string row = std::to_string(i + 1), id = name(k.id);
        {
            PerfLine l("gpu_compute_row");
            l.word("span", span).word("row", row).count("work", static_cast<uint64_t>(&r - d.rows.data()) + 1).word("id", id);
            l.count("variants", static_cast<uint64_t>(std::count_if(d.rows.begin(), d.rows.end(), [&k](const Row& o) { return o.last.id == k.id; })));
            l.word("group", box(k.group)).word("threads", r.indirect() ? std::string("indirect") : box(k.threads)).num("times", per(r.n), 2);
            l.num("timed", per(r.timed), 2).num("ms", r.timed ? r.ns / 1e6 / static_cast<double>(d.frames) : -1, 2);
            l.num("pct", r.timed && all_ns > 0 ? 100.0 * r.ns / all_ns : -1);
            out.push_back(l.text());
        }
        {
            const perf::DetailLooked& s = k.looked;
            PerfLine l("gpu_compute_binds");
            l.word("span", span).word("row", row).word("id", id).word("air", s.decoded ? "decoded" : "missing").count("images", k.images.size());
            l.count("direct", s.direct).count("table", s.table).count("empty", s.empty).count("gone", s.gone).count("unread", s.unread).count("open", s.open);
            l.num("listed", per(r.listed), 2);
            if (r.lists < perf::GpuDetail::kMaxLists) l.count("lists", r.lists);
            else l.word("lists", std::to_string(perf::GpuDetail::kMaxLists) + "+");
            l.word("writes", !s.decoded ? "unsupported" : s.writes ? "1" : "0").num("compared", per(r.compared), 2);
            l.num("repeats", r.compared ? per(r.repeats) : -1, 2);
            out.push_back(l.text());
        }
        // Images alike in all that is said here are one item, with their number behind it.
        std::vector<std::pair<std::string, size_t>> items;
        for (size_t m = 0; m < k.images.size(); ++m) {
            static constexpr const char* kAccess[] = {"r", "w", "rw", "bound"};
            const perf::DetailImage& im = k.images[m];
            const perf::DetailPeer from = m < r.peers.size() ? r.peers[m] : perf::DetailPeer{};
            const std::string by = !im.reads()                                   ? "output"
                                   : from.kind == perf::DetailPeer::kKernel ? "cs_" + name(from.id)
                                   : from.kind == perf::DetailPeer::kPass   ? perf::kGpuClassNames[static_cast<size_t>(from.cls)]
                                                                            : "unseen";
            const std::string item = std::string(kAccess[im.access]) + "/" + std::to_string(im.w) + "x" + std::to_string(im.h) + "/" +
                                     trace::token(im.format, 24, true) + "/" + by;
            const auto same = std::find_if(items.begin(), items.end(), [&item](const auto& o) { return o.first == item; });
            if (same != items.end()) ++same->second;
            else items.emplace_back(item, 1);
        }
        std::vector<std::string> lists;
        size_t said = 0;
        for (const auto& [text, n] : items) {
            const std::string item = n > 1 ? text + "*" + std::to_string(n) : text;
            if (lists.empty() || lists.back().size() + 1 + item.size() > 140) {
                if (lists.size() == 3) break;
                lists.push_back(item);
            } else {
                lists.back() += "," + item;
            }
            said += n;
        }
        for (size_t p = 0; p < lists.size(); ++p) {
            PerfLine l("gpu_compute_sources");
            l.word("span", span).word("row", row).word("id", id).word("part", std::to_string(p + 1) + "/" + std::to_string(lists.size()));
            out.push_back(l.word("listed", std::to_string(said) + "/" + std::to_string(k.images.size())).word("list", lists[p]).text());
        }
    }
    {
        // Of all vertices and indices drawn directly, those that MACHLATOR_SHARED_BUFFERS=uncached_large would move.
        const auto kverts = [&per](uint64_t v) { return per(v) / 1000.0; };
        const auto both = [](const uint64_t (&v)[2]) { return v[0] + v[1]; };
        const auto pct = [](uint64_t part, uint64_t whole) { return whole ? 100.0 * static_cast<double>(part) / static_cast<double>(whole) : -1.0; };
        PerfLine l("gpu_memory_large");
        l.word("span", span).word("min_mib", "1").num("large_kverts", kverts(both(d.large_verts))).num("large_pct", pct(both(d.large_verts), both(d.verts)));
        l.num("depth_large_kverts", kverts(d.large_verts[1])).num("depth_large_pct", pct(d.large_verts[1], d.verts[1]));
        l.num("indexed_kverts", kverts(both(d.indexed_verts))).num("large_index_kverts", kverts(both(d.large_index_verts)));
        l.num("large_index_pct", pct(both(d.large_index_verts), both(d.indexed_verts)));
        out.push_back(l.text());
    }
    return out;
}

// What the options of the GPU work came to. Nothing while none of them is set.
inline std::vector<std::string> gpu_option_lines(const char* span, const perf::GpuOptions& o) {
    std::vector<std::string> out;
    if (!o.asked) return out;
    const auto mib = [](uint64_t bytes) { return static_cast<double>(bytes) / (1024.0 * 1024.0); };
    PerfLine w("gpu_waves");
    w.word("span", span).word("state", o.waves);
    w.count("free_fragment", o.free_functions[0]).count("kept_fragment", o.kept_functions[0]);
    w.count("free_compute", o.free_functions[1]).count("kept_compute", o.kept_functions[1]);
    out.push_back(w.text());
    PerfLine m("gpu_memory_options");
    m.word("span", span).word("mip_storage", o.mip_storage).count("mip_plain", o.mip_images[0]).num("mip_plain_mib", mib(o.mip_bytes[0]));
    m.count("mip_left", o.mip_images[1]).num("mip_left_mib", mib(o.mip_bytes[1])).word("shared_buffers", o.shared_buffers);
    m.count("shared_cached", o.shared_n[1]).num("shared_cached_mib", mib(o.shared_bytes[1]));
    m.count("shared_uncached", o.shared_n[0]).num("shared_uncached_mib", mib(o.shared_bytes[0]));
    if (m.text().size() <= trace::kMaxText) {
        out.push_back(m.text());
        return out;
    }
    // After hours the counts can be too long for one line, whose last number would be cut to another one: two lines, the same words.
    PerfLine first("gpu_memory_options"), second("gpu_memory_options");
    first.word("span", span).word("part", "1/2").word("mip_storage", o.mip_storage).count("mip_plain", o.mip_images[0]);
    first.num("mip_plain_mib", mib(o.mip_bytes[0])).count("mip_left", o.mip_images[1]).num("mip_left_mib", mib(o.mip_bytes[1]));
    second.word("span", span).word("part", "2/2").word("shared_buffers", o.shared_buffers).count("shared_cached", o.shared_n[1]);
    second.num("shared_cached_mib", mib(o.shared_bytes[1])).count("shared_uncached", o.shared_n[0]);
    second.num("shared_uncached_mib", mib(o.shared_bytes[0]));
    out.push_back(first.text());
    out.push_back(second.text());
    return out;
}

// The lines of the window from `a` to `b`, none when the game showed no frame in it (a pause, the app in the background).
// `all` false: only what is worth comparing over ten minutes or half an hour.
inline std::vector<std::string> performance_lines(const char* span, const PerfSample& a, const PerfSample& b, const PerfExtra& x,
                                                  bool all) {
    std::vector<std::string> out;
    const perf::Facts &p = a.f, &q = b.f;
    const double secs = static_cast<double>(q.now_ns - p.now_ns) / 1e9;
    const perf::Summary game = perf::summarize(b.game.since(a.game)), shown = perf::summarize(b.shown.since(a.shown));
    if (secs <= 0 || game.frames == 0) return out;
    const double n = static_cast<double>(game.frames);
    const auto rate = [](const perf::Summary& s) { return s.avg_ms > 0 ? 1000.0 / s.avg_ms : -1.0; };
    const auto ms = [](uint64_t from, uint64_t to) { return static_cast<double>(to - from) / 1e6; };
    const auto a_frame = [n](uint64_t from, uint64_t to) { return static_cast<double>(to - from) / n; };
    const auto share = [](uint64_t part, uint64_t whole) {
        return whole ? 100.0 * static_cast<double>(part) / static_cast<double>(whole) : -1.0;
    };

    // GPU work by its timestamps where they are taken, else from the submit to the end as the CPU sees it.
    const bool timestamps = q.gpu_timestamp_ns > p.gpu_timestamp_ns;
    const double gpu_ms = timestamps ? ms(p.gpu_timestamp_ns, q.gpu_timestamp_ns) : ms(p.gpu_busy_ns, q.gpu_busy_ns);
    const bool gpu_known = timestamps || q.gpu_busy_ns > p.gpu_busy_ns;

    perf::WhereFacts w;
    w.frame_ms = game.avg_ms;
    w.limit_ms = ms(p.limit_ns, q.limit_ns) / n;
    w.gpu_wait_ms = ms(p.gpu_wait_ns, q.gpu_wait_ns) / n;
    w.image_wait_ms = ms(p.image_wait_ns, q.image_wait_ns) / n;
    w.gpu_busy_pct = gpu_known ? std::min(100.0, gpu_ms / (secs * 10.0)) : -1.0;
    w.top_thread_pct = x.top_thread_pct;
    w.effective_limit = q.fps_limit;
    if (q.thermal_cap_fps && (!w.effective_limit || q.thermal_cap_fps < w.effective_limit))
        w.effective_limit = q.thermal_cap_fps;

    {
        PerfLine l("frame");
        l.word("span", span).num("secs", secs, 0).num("fps", rate(game)).num("out_fps", rate(shown)).num("avg_ms", game.avg_ms, 2);
        l.num("p50_ms", game.p50_ms).num("p95_ms", game.p95_ms).num("p99_ms", game.p99_ms).num("max_ms", game.max_ms);
        l.num("low1_fps", game.low1_fps).count("frames", game.frames).count("gaps", game.gaps);
        l.word("limit", q.fps_limit ? std::to_string(q.fps_limit) : "none");
        l.word("held_by", perf::held_by(w));
        out.push_back(l.text());
    }
    {
        const double thread = static_cast<double>(q.present_thread_frames - p.present_thread_frames);
        PerfLine l("cpu");
        l.word("span", span);
        l.num("thread_ms", thread > 0 ? ms(p.present_thread_cpu_ns, q.present_thread_cpu_ns) / thread : -1, 2);
        l.num("cores", b.process_cpu_ns > a.process_cpu_ns && a.process_cpu_ns
                           ? static_cast<double>(b.process_cpu_ns - a.process_cpu_ns) / 1e9 / secs : -1, 2);
        l.word("top", x.top_thread.empty() ? "unsupported" : x.top_thread).num("top_pct", x.top_thread_pct, 0);
        l.num("lock_ms", ms(p.queue_lock_ns, q.queue_lock_ns) / n, 3).count("locks", q.queue_lock_waits - p.queue_lock_waits);
        l.num("wait_done_ms", ms(p.wait_completed_ns, q.wait_completed_ns) / n, 2);
        l.count("wait_done", q.wait_completed - p.wait_completed);
        out.push_back(l.text());
    }
    {
        PerfLine l("gpu");
        l.word("span", span).num("busy_pct", w.gpu_busy_pct, 0).num("busy_ms", gpu_known ? gpu_ms / n : -1, 2);
        l.word("basis", !gpu_known ? "none" : timestamps ? "timestamps" : "queue");
        l.num("submits", a_frame(p.command_buffers, q.command_buffers)).num("draws", a_frame(p.draws, q.draws), 0);
        l.num("dispatches", a_frame(p.dispatches, q.dispatches), 0).num("passes", a_frame(p.render_passes, q.render_passes));
        l.num("passes_split", a_frame(p.render_passes_split, q.render_passes_split)).word("clock", "unsupported");
        out.push_back(l.text());
    }
    {
        PerfLine l("thermal");
        l.word("span", span).word("status", thermal_name(q.thermal_status));
        l.num("headroom", q.thermal_headroom, 2).word("cap", q.thermal_cap_fps ? std::to_string(q.thermal_cap_fps) : "off");
        l.num("period_ms", q.paced_ns > 0 ? static_cast<double>(q.paced_ns) / 1e6 : -1);
        out.push_back(l.text());
    }
    if (!all) return out;
    {
        // What the work waits for between its parts. The times are the measured frames', the counts are of all frames.
        const bool timed = x.gpu.frames > 0;
        const double m = timed ? static_cast<double>(x.gpu.frames) * 1e6 : 1.0;
        PerfLine l("gpu_sync");
        l.word("span", span).num("cuts", a_frame(p.event_cuts, q.event_cuts), 2).num("uncut", a_frame(p.event_uncut, q.event_uncut), 2);
        l.num("joined", a_frame(p.event_joined, q.event_joined), 2).num("stood", a_frame(p.event_stood, q.event_stood), 2);
        l.num("held_ms", ms(p.event_held_ns, q.event_held_ns) / n, 2);
        l.num("barriers", a_frame(p.barriers, q.barriers)).num("wide", a_frame(p.barriers_wide, q.barriers_wide));
        l.num("compute_joined", a_frame(p.compute_joined, q.compute_joined), 2).num("passes_joined", a_frame(p.passes_joined, q.passes_joined));
        l.num("gap_ms", timed ? x.gpu.gap_ns / m : -1, 2).num("cut_ms", timed ? x.gpu.cut_ns / m : -1, 2);
        l.num("outside_ms", timed ? x.gpu.outside_ns / m : -1, 2);
        out.push_back(l.text());
    }
    if (x.gpu.state != perf::GpuReport::State::kOff) {
        // The barriers of all frames by reason, for the run with the GPU pass check on.
        static constexpr const char* kNames[] = {"compute", "compute_in", "finish", "start", "copy_in", "copies", "layout", "init", "host"};
        static_assert(std::size(kNames) == std::size(decltype(p.barriers_by){}));
        PerfLine l("gpu_barriers");
        l.word("span", span);
        for (size_t i = 0; i < std::size(kNames); ++i) l.num(kNames[i], a_frame(p.barriers_by[i], q.barriers_by[i]), 2);
        l.num("spared", a_frame(p.barriers_spared, q.barriers_spared), 2);
        out.push_back(l.text());
    }
    {
        // How the passes follow one another: why the pass in front could not be gone on with, or that it could (ready).
        static constexpr const char* kNames[] = {"apart", "other", "ready", "clears", "undefined", "dropped", "shape", "special"};
        static_assert(std::size(kNames) == std::size(decltype(p.pass_next){}));
        PerfLine l("gpu_joins");
        l.word("span", span);
        for (size_t i = 0; i < std::size(kNames); ++i) l.num(kNames[i], a_frame(p.pass_next[i], q.pass_next[i]), 2);
        l.num("joined", a_frame(p.passes_joined, q.passes_joined), 2).num("parted", a_frame(p.passes_parted, q.passes_parted), 2);
        l.num("empty", a_frame(p.passes_empty, q.passes_empty), 2).num("clear_only", a_frame(p.passes_cleared, q.passes_cleared), 2);
        l.num("clear_folds", a_frame(p.passes_fold, q.passes_fold), 2);
        out.push_back(l.text());
    }
    {
        // Passes with depth alone (shadows, a depth prepass), and what their vertex functions work out for a fragment stage that
        // is not there. Turnip leaves it out only with MACHLATOR_EMPTY_FRAGMENT=1 (trimmed=1).
        const double verts = static_cast<double>(q.unread_verts - p.unread_verts);
        PerfLine l("gpu_depth");
        l.word("span", span).num("passes", a_frame(p.depth_passes, q.depth_passes), 2).num("draws", a_frame(p.depth_draws, q.depth_draws));
        l.num("kverts", a_frame(p.depth_verts, q.depth_verts) / 1e3).num("unread_draws", a_frame(p.unread_draws, q.unread_draws));
        l.num("unread_kverts", verts / n / 1e3);
        l.num("unread_outputs", verts > 0 ? static_cast<double>(q.unread_outputs - p.unread_outputs) / verts : 0, 2);
        l.word("trimmed", q.unread_trimmed ? "1" : "0");
        out.push_back(l.text());
    }
    {
        // The queue's time as check=gpu has it without timestamps, and the part of it in submissions that also wait for the
        // swapchain image: the time that is not work is at most this.
        PerfLine l("gpu_queue");
        l.word("span", span).num("busy_ms", q.gpu_busy_ns > p.gpu_busy_ns ? ms(p.gpu_busy_ns, q.gpu_busy_ns) / n : -1, 2);
        l.num("screen_ms", ms(p.gpu_screen_ns, q.gpu_screen_ns) / n, 2).num("screen_submits", a_frame(p.gpu_screen_n, q.gpu_screen_n), 2);
        out.push_back(l.text());
    }
    {
        // Area x texel of the attachments, in MiB a frame. No driver here counts what really went over the bus.
        const auto mib = [&](uint64_t from, uint64_t to) { return a_frame(from, to) / 1048576.0; };
        PerfLine l("bandwidth");
        l.word("span", span).word("basis", "attachments").num("load", mib(p.att_load_bytes, q.att_load_bytes));
        l.num("clear", mib(p.att_clear_bytes, q.att_clear_bytes)).num("store", mib(p.att_store_bytes, q.att_store_bytes));
        l.num("dropped", mib(p.att_drop_bytes, q.att_drop_bytes)).num("store_unnamed", mib(p.att_late_bytes, q.att_late_bytes));
        l.num("copies", mib(p.copy_bytes, q.copy_bytes)).word("sampled", "unsupported").word("counters", "unsupported").word("unit", "MiB");
        out.push_back(l.text());
    }
    {
        // What the game named in the end for the attachments of `store_unnamed`; the rest it never named. All are stored.
        const auto mib = [&](uint64_t from, uint64_t to) { return a_frame(from, to) / 1048576.0; };
        PerfLine l("gpu_stores");
        l.word("span", span).word("basis", "attachments").num("unnamed", mib(p.att_late_bytes, q.att_late_bytes));
        l.num("kept", mib(p.att_late_kept_bytes, q.att_late_kept_bytes)).num("dropped", mib(p.att_late_drop_bytes, q.att_late_drop_bytes));
        out.push_back(l.word("unit", "MiB").text());
    }
    {
        // Window deltas, unlike check=cache. Sampler creation is a run total: most happens at load.
        const auto delta = [](uint64_t a, uint64_t b) { return b >= a ? b - a : b; };
        PerfLine l("render");
        l.word("span", span).word("complete", q.complete_draws ? "on" : "off").word("async", q.async_build ? "on" : "off");
        l.word("filter", q.filter_mode).count("samplers_run", q.changed_samplers);
        l.count("skipped", delta(p.draws_skipped, q.draws_skipped)).count("deferred", delta(p.draws_deferred, q.draws_deferred));
        l.count("waits", delta(p.pipeline_waits, q.pipeline_waits)).num("wait_ms", delta(p.pipeline_wait_ns, q.pipeline_wait_ns) / 1e6, 1);
        out.push_back(l.text());
    }
    {
        PerfLine l("pacing");
        l.word("span", span).num("limit_ms", w.limit_ms, 2).num("gpu_wait_ms", w.gpu_wait_ms, 2);
        l.num("image_wait_ms", w.image_wait_ms, 2).num("late_start_ms", ms(p.late_start_ns, q.late_start_ns) / n, 2);
        l.num("even_pct", game.near_median_pct, 0).num("out_even_pct", shown.frames ? shown.near_median_pct : -1, 0);
        out.push_back(l.text());
    }
    if (q.fps_limit == 60) {
        // Reuse the histogram of real game commits. A thermal hold can come and go within one window.
        const bool capped = p.thermal_cap_fps || q.thermal_cap_fps || q.last_thermal_ns > p.now_ns;
        const bool changed = p.fps_limit != q.fps_limit || q.limit_changes != p.limit_changes;
        PerfLine l("frame_budget");
        l.word("span", span).count("target", q.fps_limit).count("frames", game.frames);
        l.count("ge25", game.ge25).count("ge50", game.ge50).count("ge100", game.ge100);
        l.count("wake1", q.late_wakes - p.late_wakes).count("capped", capped).count("changed", changed);
        l.count("generated", (q.generated_by_game - p.generated_by_game) + (q.generated_by_runtime - p.generated_by_runtime));
        out.push_back(l.text());

        const auto timer = q.timer_waits - p.timer_waits, fallback = q.fallback_waits - p.fallback_waits;
        const auto sleeps = q.standard_waits - p.standard_waits + timer + fallback;
        PerfLine wait("limiter");
        wait.word("span", span).count("sleeps", sleeps).count("timerfd", timer).count("fallback", fallback);
        wait.num("late_ms", sleeps ? ms(p.overshoot_ns, q.overshoot_ns) / static_cast<double>(sleeps) : -1, 2);
        out.push_back(wait.text());

        const auto& slow = b.game.slow;
        if (slow.ns > 0) {
            PerfLine line("slow_frame");
            line.word("span", span).num("wall_ms", slow.ns / 1e6, 2).num("cpu_ms", slow.cpu_ns / 1e6, 2);
            line.num("limit_ms", slow.waits.limit / 1e6, 2).num("late_ms", slow.waits.overshoot / 1e6, 2);
            line.num("gpu_wait_ms", slow.waits.gpu / 1e6, 2).num("image_wait_ms", slow.waits.acquire / 1e6, 2);
            out.push_back(line.text());
        }
        const auto& m = x.memory;
        if (m.samples) {
            PerfLine line("memory_window");
            line.word("span", span).count("samples", m.samples);
            line.num("available_min", m.available_min == UINT64_MAX ? -1.0 : static_cast<double>(m.available_min >> 20), 0);
            line.num("rss_max", m.rss_max ? static_cast<double>(m.rss_max >> 20) : -1.0, 0);
            line.num("swap_max", m.has_swap ? static_cast<double>(m.swap_max >> 20) : -1.0, 0);
            out.push_back(line.count("trims", m.trims).word("unit", "MiB").text());
        }
    }
    {
        const uint64_t times = q.shown - p.shown;
        PerfLine l("present");
        l.word("span", span).count("shown", times).count("failed", q.present_failed - p.present_failed);
        l.num("call_ms", times ? ms(p.present_call_ns, q.present_call_ns) / static_cast<double>(times) : -1, 2);
        l.num("latency_ms", times ? ms(p.latency_ns, q.latency_ns) / static_cast<double>(times) : -1);
        l.num("out_p95_ms", shown.frames ? shown.p95_ms : -1).num("out_p99_ms", shown.frames ? shown.p99_ms : -1);
        l.num("refresh_hz", q.refresh_ns > 0 ? 1e9 / static_cast<double>(q.refresh_ns) : -1).word("hdr", q.hdr_output ? "on" : "off");
        l.word("enlarged_by", q.present_upscaler == 1 ? "fsr1" : q.present_upscaler == 2 ? "sgsr1" : "none");
        out.push_back(l.text());
    }
    {
        // Of the run so far: most of both happens in the first minutes, and a window without any has no rate.
        PerfLine l("cache");
        l.word("span", "run").count("shaders", q.shaders_cached + q.shaders_new);
        l.num("shader_hit_pct", share(q.shaders_cached, q.shaders_cached + q.shaders_new)).num("shader_ms", ms(0, q.shader_ns), 0);
        l.count("pipelines", q.pipelines_cached + q.pipelines_new);
        l.num("pipeline_hit_pct", share(q.pipelines_cached, q.pipelines_cached + q.pipelines_new));
        l.num("pipeline_ms", ms(0, q.pipeline_ns), 0).count("waits", q.pipeline_waits).num("wait_ms", ms(0, q.pipeline_wait_ns), 0);
        l.count("draws_skipped", q.draws_skipped);
        l.num("staging_reuse_pct", share(q.staging_reused, q.staging_reused + q.staging_new));
        out.push_back(l.text());
    }
    {
        const uint64_t temporal = q.temporal - p.temporal, spatial = q.spatial - p.spatial;
        PerfLine l("upscale");
        l.word("span", span).word("kind", temporal ? "temporal" : spatial ? "spatial" : "none");
        l.word("by", temporal ? upscaler_name(q.upscaler) : spatial ? "basic" : "none");
        if (temporal) {
            l.size("in", q.upscale_in_w, q.upscale_in_h).size("out", q.upscale_out_w, q.upscale_out_h);
            l.word("inputs", upscale_inputs(q.temporal_inputs)).count("resets", q.temporal_reset - p.temporal_reset);
        }
        l.size("scene", x.scene.w, x.scene.h).num("scene_pct", x.scene.w ? x.scene.share_pct : -1, 0);
        l.size("drawable", q.drawable_w, q.drawable_h).size("screen", q.screen_w, q.screen_h);
        out.push_back(l.text());
    }
    {
        const uint64_t by_game = q.generated_by_game - p.generated_by_game;
        const uint64_t by_runtime = q.generated_by_runtime - p.generated_by_runtime;
        PerfLine l("framegen");
        l.word("span", span).word("state", by_game ? "game" : by_runtime ? "runtime" : q.frame_gen ? "waiting" : "off");
        l.count("factor", q.frame_gen).num("fps", rate(game)).num("out_fps", rate(shown));
        l.count("generated", by_game + by_runtime).count("left_out", q.generated_left_out - p.generated_left_out);
        out.push_back(l.text());
    }
    return out;
}

// Whether memory only ever grows: the lowest value of each of the last windows, looked at together. A cache that fills and
// empties has low points that stay; a leak lifts them every time. Values in bytes, one call a window.
class GrowthWatch {
public:
    static constexpr int kWindows = 6;
    struct Result {
        bool full = false;      // kWindows windows were seen
        bool every_time = false;  // each low point lies above the one before
        uint64_t first = 0, last = 0;  // the oldest and the newest low point
    };
    Result add(uint64_t low) {
        for (int i = 0; i + 1 < kWindows; ++i) low_[i] = low_[i + 1];
        low_[kWindows - 1] = low;
        if (n_ < kWindows) ++n_;
        Result r;
        r.full = n_ == kWindows;
        r.first = low_[kWindows - n_];
        r.last = low;
        r.every_time = r.full;
        for (int i = kWindows - n_; i + 1 < kWindows; ++i) r.every_time = r.every_time && low_[i + 1] > low_[i];
        return r;
    }

private:
    uint64_t low_[kWindows] = {};
    int n_ = 0;
};

}  // namespace machlator::game
