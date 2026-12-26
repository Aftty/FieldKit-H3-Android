#pragma once

// What the dispatches of the measured frames are made of, and in what memory the vertices of their draws lie
// (MACHLATOR_GPU_DETAIL; metal_runtime_diag_gpu_detail.inl fills it, game/perf_report.hpp writes the lines). A kernel stands
// under the first six bytes of its function's hash, as in gpu_units.hpp: never under the name the game gave it.
//
// What is found belongs to a command buffer and is added up with the frame's times, when all of its buffers are done
// (GpuDetails::add): so it is of the same frames as GpuReport, and a frame that is not counted there is not counted here.
//
// No Vulkan here: tests/test_hitman/perf_test.cpp.

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "gpu_units.hpp"

namespace machlator::perf {

struct DetailImage {
    enum Access : uint8_t { kRead, kWrite, kReadWrite, kBound };  // kBound: all that is known
    enum Packed : uint8_t { kUnknown, kNo, kYes };
    const char* format = "";  // a word that stays
    uint32_t w = 0, h = 0;  // of its first level
    uint32_t mip = 0, mips = 1, layer = 0, layers = 1;  // the first one and how many, in the image
    uint32_t slot = 0;         // tells it from the others
    uint64_t memory = 0;       // tells the image from others, whatever view of it this is; 0 = not known
    Access access = kRead;
    Packed packed = kUnknown;  // the driver's lossless compression
    bool storage = false;      // it was made to be written by shaders
    bool target = false;       // ... to be drawn into
    bool reads() const { return access != kWrite; }
    bool writes() const { return access == kWrite || access == kReadWrite; }
};

// How far the textures of a dispatch are known. All zero but `direct`: it names no other.
struct DetailLooked {
    bool decoded = false;    // the kernel's AIR was there: what it takes is known, not only what is bound
    uint32_t direct = 0;     // textures among its arguments
    uint32_t table = 0;      // ... it takes out of the game's tables, by a way that is known
    uint32_t empty = 0;      // of both: nothing is there
    uint32_t gone = 0;       // ... a number that belongs to no living texture
    uint32_t unread = 0;     // ... the table lies where the CPU cannot look
    uint32_t open = 0;       // the way depends on the thread or is not understood
    bool writes = false;     // it writes buffers
    bool complete() const { return decoded && gone == 0 && unread == 0 && open == 0; }
};

struct DetailDispatch {
    static constexpr uint32_t kNoUnit = UINT32_MAX;
    uint64_t id = 0;
    uint32_t group[3] = {};    // threads of a group
    uint32_t threads[3] = {};  // of the dispatch, 0 = its size is in a buffer
    bool free_waves = false;   // MACHLATOR_FREE_WAVES
    bool in_table = false;     // it may have images that are not listed: in the game's own tables, where they could not be followed
    std::vector<DetailImage> images;
    DetailLooked looked;
    uint64_t inputs = 0;        // a number for the rest of what it was given (constants, addresses of buffers)
    bool inputs_known = false;  // ... which is all of it
    uint32_t unit = kNoUnit;    // GpuBuffer::units: the one it is part of
    double ns = -1;             // its own time; negative: it has none
};

// A render pass that draws into images.
struct DetailPass {
    uint32_t unit = DetailDispatch::kNoUnit;
    uint32_t before = 0;  // so many dispatches of the buffer came first
    std::vector<uint64_t> images;  // DetailImage::memory
};

struct DetailDraws {
    // Draws and the vertices they ask for; those whose vertices (indices) lie in memory the CPU's caches hold as well; those
    // whose vertex function fetches for itself, where that is not known. [1]: the passes without a colour.
    uint64_t draws[2] = {}, verts[2] = {}, cached_verts[2] = {}, cached_index_verts[2] = {}, pulled_verts[2] = {};
    // ... of them where that is a buffer of at least kLarge bytes: all that MACHLATOR_SHARED_BUFFERS=uncached_large moves.
    uint64_t indexed_verts[2] = {}, large_verts[2] = {}, large_index_verts[2] = {};
    static constexpr uint64_t kLarge = 1ULL << 20;
    void add(const DetailDraws& o) {
        for (int i = 0; i < 2; ++i) {
            draws[i] += o.draws[i], verts[i] += o.verts[i], cached_verts[i] += o.cached_verts[i];
            cached_index_verts[i] += o.cached_index_verts[i], pulled_verts[i] += o.pulled_verts[i];
            indexed_verts[i] += o.indexed_verts[i], large_verts[i] += o.large_verts[i], large_index_verts[i] += o.large_index_verts[i];
        }
    }
};

// Of one command buffer.
struct DetailBuffer {
    std::vector<DetailDispatch> dispatches;
    std::vector<DetailPass> passes;
    DetailDraws draws;
};

// Who last wrote an image a dispatch reads, as far as the render passes and the kernels before it in the measured frame say. A
// kernel's writes are told apart by level and layer, a pass's are not.
struct DetailPeer {
    enum Kind : uint8_t { kNone, kPass, kKernel };  // kNone: neither, so a copy, the CPU, an earlier frame, or something not known
    Kind kind = kNone;
    GpuClass cls = GpuClass::kCopy;  // kPass
    uint64_t id = 0;                 // kKernel
};

struct GpuDetail : DetailDraws {
    static constexpr size_t kMaxRows = 128;
    struct Row {
        DetailDispatch last;  // the one of which the most is known, of several the last
        std::vector<DetailPeer> peers;  // of last.images
        uint64_t n = 0;
        uint64_t same = 0;     // ... of the size and with the images of an earlier one of the same frame
        uint64_t repeats = 0;  // ... and with the same constants and buffers as well
        uint64_t compared = 0;  // so many of them could be told apart that way at all
        uint64_t listed = 0;   // so many had every image found
        uint64_t with_images = 0;  // ... had any
        uint64_t lists = 0;    // different lists of images, kMaxLists at most
        uint64_t timed = 0;    // so many have a time of their own
        double ns = 0;         // ... which is this together
        uint64_t work() const { return n * std::max<uint64_t>(1, uint64_t{last.threads[0]} * last.threads[1] * last.threads[2]); }
        bool indirect() const { return last.threads[0] == 0; }
    };
    static constexpr size_t kMaxLists = 64;
    bool on = false;
    bool split = false;  // every dispatch has times of its own, and runs alone for that
    uint64_t frames = 0;
    uint64_t dispatches = 0, left_out = 0;  // left_out: more kinds than there is room for
    std::vector<Row> rows;  // by work, most first

    // The rows by their time, the longest first. Those of an indirect dispatch have no work to be sorted by.
    std::vector<const Row*> by_time() const {
        std::vector<const Row*> out;
        for (const Row& r : rows) {
            if (r.timed) out.push_back(&r);
        }
        std::stable_sort(out.begin(), out.end(), [](const Row* a, const Row* b) { return a->ns > b->ns; });
        return out;
    }
};

// Sums up. One thread at a time.
class GpuDetails {
public:
    // One frame: its buffers in the order they were submitted, `times` the same ones after GpuFrames::add took them (their
    // units have a class then).
    void add(std::vector<DetailBuffer>& frame, const std::vector<GpuBuffer>& times) {
        ++r_.frames;
        seen_.clear();
        asked_.clear();
        written_.clear();
        for (size_t b = 0; b < frame.size(); ++b) {
            DetailBuffer& f = frame[b];
            r_.DetailDraws::add(f.draws);
            const auto unit = [&](uint32_t u) { return b < times.size() && u < times[b].units.size() ? &times[b].units[u] : nullptr; };
            size_t pass = 0;
            for (size_t i = 0; i <= f.dispatches.size(); ++i) {
                for (; pass < f.passes.size() && f.passes[pass].before <= i; ++pass) {
                    const GpuUnit* const u = unit(f.passes[pass].unit);
                    for (const uint64_t m : f.passes[pass].images) written_[m].push_back({0, UINT32_MAX, 0, UINT32_MAX, {DetailPeer::kPass, u ? u->cls : GpuClass::kCopy, 0}});
                }
                if (i == f.dispatches.size()) break;
                DetailDispatch& d = f.dispatches[i];
                const GpuUnit* const u = unit(d.unit);  // with others in it the time is not this one's
                d.ns = u && u->kind == UnitKind::kDispatch && u->draws == 1 ? std::max(0.0, u->end_ns - u->begin_ns) : -1;
                add(d);
            }
        }
    }
    GpuDetail take() {
        GpuDetail out = std::move(r_);
        r_ = GpuDetail{};
        lists_.clear();
        std::stable_sort(out.rows.begin(), out.rows.end(), [](const auto& a, const auto& b) { return a.work() > b.work(); });
        return out;
    }

private:
    struct Write {
        uint32_t mip, mips, layer, layers;
        DetailPeer by;
    };
    static uint64_t mixed(uint64_t h, uint64_t v) { return (h ^ v) * 1099511628211ULL; }
    static bool more_known(const DetailDispatch& a, const DetailDispatch& b) {  // a at least as much as b
        if (a.looked.complete() != b.looked.complete()) return a.looked.complete();
        return a.images.size() >= b.images.size();
    }
    std::vector<DetailPeer> peers_of(const DetailDispatch& d) const {
        std::vector<DetailPeer> out(d.images.size());
        for (size_t i = 0; i < d.images.size(); ++i) {
            const DetailImage& m = d.images[i];
            const auto it = m.reads() && m.memory ? written_.find(m.memory) : written_.end();
            if (it == written_.end()) continue;
            for (size_t w = it->second.size(); w-- > 0;) {
                const Write& o = it->second[w];
                const auto meets = [](uint64_t a, uint64_t an, uint64_t b, uint64_t bn) { return a < b + bn && b < a + an; };
                if (!meets(m.mip, m.mips, o.mip, o.mips) || !meets(m.layer, m.layers, o.layer, o.layers)) continue;
                out[i] = o.by;
                break;
            }
        }
        return out;
    }
    void add(const DetailDispatch& d) {
        ++r_.dispatches;
        uint64_t h = mixed(1469598103934665603ULL, d.id);
        for (int i = 0; i < 3; ++i) h = mixed(mixed(h, d.group[i]), d.threads[i]);
        uint64_t images = 1469598103934665603ULL;
        for (const DetailImage& m : d.images) images = mixed(mixed(images, m.slot), m.access);
        h = mixed(h, images);
        // Without an image, or with some that are not known, nothing says that it is the same work.
        const bool same = !seen_.insert(h).second && !d.images.empty() && !d.in_table;
        // The size of an indirect one is not known: nothing says that it is the same again.
        const bool comparable = d.looked.complete() && d.inputs_known && d.threads[0] != 0;
        const bool repeats = comparable && !asked_.insert(mixed(h, d.inputs)).second;
        const std::vector<DetailPeer> peers = peers_of(d);
        for (const DetailImage& m : d.images) {
            if (m.writes() && m.memory) written_[m.memory].push_back({m.mip, m.mips, m.layer, m.layers, {DetailPeer::kKernel, GpuClass::kCompute, d.id}});
        }
        size_t at = 0;
        for (; at < r_.rows.size(); ++at) {
            const DetailDispatch& o = r_.rows[at].last;
            if (o.id == d.id && std::equal(d.group, d.group + 3, o.group) && std::equal(d.threads, d.threads + 3, o.threads)) break;
        }
        if (at == r_.rows.size()) {
            if (at >= GpuDetail::kMaxRows) return void(++r_.left_out);
            r_.rows.push_back({d, peers});
            lists_.emplace_back();
        } else if (more_known(d, r_.rows[at].last)) {
            r_.rows[at].last = d;
            r_.rows[at].peers = peers;
        }
        GpuDetail::Row& r = r_.rows[at];
        ++r.n;
        r.same += same;
        r.repeats += repeats;
        r.compared += comparable;
        r.listed += d.looked.complete();
        r.with_images += !d.images.empty();
        if (lists_[at].size() < GpuDetail::kMaxLists && lists_[at].insert(images).second) ++r.lists;
        if (d.ns >= 0) ++r.timed, r.ns += d.ns;
    }

    GpuDetail r_;
    std::vector<std::unordered_set<uint64_t>> lists_;  // of r_.rows
    std::unordered_set<uint64_t> seen_, asked_;                // of the frame
    std::unordered_map<uint64_t, std::vector<Write>> written_;  // of the frame, by DetailImage::memory
};

// What the options of the native GPU work came to: what was asked for and what is really so.
struct GpuOptions {
    const char* waves = "off";  // off, on, one_size, unsupported
    uint64_t free_functions[2] = {}, kept_functions[2] = {};  // in pipelines so far, fragment / compute
    const char* mip_storage = "plain";  // plain, other, all
    uint64_t mip_images[2] = {}, mip_bytes[2] = {};  // made so far, without compression / left to the driver
    const char* shared_buffers = "cached";  // cached, uncached, uncached_large
    uint64_t shared_n[2] = {}, shared_bytes[2] = {};  // made so far, in uncached / cached memory
    bool asked = false;  // one of them is set
};

}  // namespace machlator::perf
