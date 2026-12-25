// metal_runtime.cpp, part: checks for a picture that is dark or grainy (FKH3 stage=render).
// Included by metal_runtime.cpp inside its anonymous namespace, at this point of the file: one translation unit,
// so everything above in metal_runtime.cpp and its earlier parts is visible here.

// Three switches, all off unless asked for, for a game whose start is traced (core/startup_trace.hpp):
//
// MACHLATOR_RENDER_CHECK=1: every 60 s three lines (2 to 600: every so many seconds).
//   stage=render check=events: whether GPU work was submitted before the event it waits for. early > 0 with shared_order=off is
//     what MACHLATOR_SHARED_EVENT_ORDER=1 changes; early=0 says that the event order is not what is wrong with the picture.
//   stage=render check=top_levels: how many of the largest levels of the block-compressed textures were never written
//     (stage=graphics check=textures says only that level 0 was not), and the uploads this runtime turned down: a texture whose
//     top levels were refused looks the same there as one the game has not filled.
//   stage=render check=history: in one frame, the render targets that are read before that frame draws to them. prev = drawn in
//     the frame before: what the history of a temporal filter (or of reflections) is, whatever its shader is called.
//     prev=0 with compute_images=0: nothing is carried from frame to frame, so no temporal filter runs. compute_images: large
//     textures a kernel is given and may write; which of them it writes is not known here, so with prev=0 they leave it open.
//     A bind is not a sample, and frames recorded ahead of the present before them are counted one frame early: prev says that
//     there is a history, not that the filter uses it well.
//   They count what is counted anyway; tex_hist's table is gone through once a minute, no GPU work, no copies.
//
// MACHLATOR_TOP_MIP_MARK=1: level 0 of a new block-compressed texture is filled with one flat colour (magenta; white for one
//   channel) before the game writes it. Magenta surfaces in the picture = shaders do read levels nobody wrote. None = the
//   missing levels are not sampled, and top_missing is no fault. It changes the picture by intent and costs a copy for each
//   new texture: only to find out, never to play. Memory: one buffer of 1 MiB for each block pattern in use (six at most).
//
// MACHLATOR_LIGHT_CHECK=1: every 60 s (2 to 600: every so many seconds, ten times in a run at most) one frame is looked at from
//   its first pass to the finished picture: 256 places of every target that shows the whole view, copied by the GPU behind the
//   pass that drew it. stage=render check=light says how many of the places are nearly black in the finished picture;
//   check=light_pass gives for each target the mean at those places and at the others (metal_runtime_light_check.hpp). The first
//   target in which the two part company is where the picture gets dark. Only the means are written, never a picture. The frame
//   looked at takes longer (a barrier behind each of its passes), the ones between are as always; memory: 1.5 MiB.
namespace render_check {
constexpr uint64_t kPatternBytes = 1u << 20;

bool asked(const char* name) {
    const char* v = std::getenv(name);
    return v && v[0] == '1' && v[1] == 0;
}
int64_t period_ns(const char* name) {
    const char* v = std::getenv(name);
    const long n = v ? std::strtol(v, nullptr, 10) : 0;
    return n < 1 || n > 600 ? 0 : (n == 1 ? 60 : int64_t{n}) * 1'000'000'000;
}
// Between two rounds of lines; 0 = none.
int64_t every_ns() {
    static const int64_t s_ns = period_ns("MACHLATOR_RENDER_CHECK");
    return s_ns;
}
bool mark_on() {
    static const bool s_on = asked("MACHLATOR_TOP_MIP_MARK");
    return s_on;
}

// One block of the format in the mark's colour; 0 bytes for a format without one here (BC6H, ETC2, EAC).
struct Pattern {
    uint32_t bytes = 0;
    uint8_t block[16]{};
};
Pattern pattern_of(VkFormat f) {
    // BC1: both end points magenta, every index 0. BC7: mode 6, end points (127, 0, 127, 127) with p-bit 1.
    static constexpr uint8_t kBc1[8] = {0x1F, 0xF8, 0x1F, 0xF8, 0, 0, 0, 0}, kFull[8] = {0xFF, 0xFF, 0, 0, 0, 0, 0, 0},
                             kFullSigned[8] = {0x7F, 0x7F, 0, 0, 0, 0, 0, 0};
    static constexpr uint8_t kBc7[16] = {0xC0, 0xFF, 0x1F, 0x00, 0xF8, 0xFF, 0xFF, 0xFF, 0x01};
    static constexpr uint8_t kAstc[16] = {0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF};
    Pattern p;
    const auto put = [&p](const uint8_t* from, uint32_t n) {
        std::memcpy(p.block + p.bytes, from, n);
        p.bytes += n;
    };
    if (f >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && f <= VK_FORMAT_BC1_RGBA_SRGB_BLOCK) {
        put(kBc1, 8);
    } else if (f == VK_FORMAT_BC2_UNORM_BLOCK || f == VK_FORMAT_BC2_SRGB_BLOCK) {
        static constexpr uint8_t kOpaque[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
        put(kOpaque, 8);
        put(kBc1, 8);
    } else if (f == VK_FORMAT_BC3_UNORM_BLOCK || f == VK_FORMAT_BC3_SRGB_BLOCK) {
        put(kFull, 8);
        put(kBc1, 8);
    } else if (f == VK_FORMAT_BC4_UNORM_BLOCK) {
        put(kFull, 8);
    } else if (f == VK_FORMAT_BC4_SNORM_BLOCK) {
        put(kFullSigned, 8);
    } else if (f == VK_FORMAT_BC5_UNORM_BLOCK || f == VK_FORMAT_BC5_SNORM_BLOCK) {
        const uint8_t* const full = f == VK_FORMAT_BC5_UNORM_BLOCK ? kFull : kFullSigned;
        put(full, 8);
        put(full, 8);
    } else if (f == VK_FORMAT_BC7_UNORM_BLOCK || f == VK_FORMAT_BC7_SRGB_BLOCK) {
        put(kBc7, 16);
    } else if (f >= VK_FORMAT_ASTC_4x4_UNORM_BLOCK && f <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK) {
        put(kAstc, 16);
    }
    return p;
}

std::mutex g_mtx;  // a leaf: the pattern buffers
std::vector<std::pair<Pattern, vk::VkAllocatedBuffer>> g_patterns;
std::atomic<uint64_t> g_marked{0}, g_unmarked{0};
VkBuffer pattern_buffer(const Pattern& p) {
    std::lock_guard lock(g_mtx);
    for (const auto& [have, buf] : g_patterns) {
        if (have.bytes == p.bytes && std::memcmp(have.block, p.block, p.bytes) == 0) return buf.buffer;
    }
    vk::VkAllocatedBuffer buf{};
    if (!g_vk->create_buffer(kPatternBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, buf) || !buf.mapped) {
        return VK_NULL_HANDLE;
    }
    for (uint64_t at = 0; at + p.bytes <= kPatternBytes; at += p.bytes) std::memcpy(static_cast<uint8_t*>(buf.mapped) + at, p.block, p.bytes);
    g_patterns.emplace_back(p, buf);
    return buf.buffer;
}

// note_slot_live: a new texture, its layout transition already in the init batch. The mark goes behind that, and in front of
// everything the game writes later.
void on_new_texture(const MlrMTLTexture* t) {
    if (!t || t->view_levels != 0 || t->vk_img.image == VK_NULL_HANDLE || t->vk_img.mip_levels < 2 || t->vk_img.depth > 1) return;
    uint32_t blk_bytes = 4;
    TextureBlock dim;
    vk_format_block_info(t->vk_img.format, blk_bytes, dim);
    if (!dim.compressed()) return;
    const Pattern p = pattern_of(t->vk_img.format);
    const VkBuffer src = p.bytes == blk_bytes ? pattern_buffer(p) : VK_NULL_HANDLE;
    if (src == VK_NULL_HANDLE) {
        g_unmarked.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    // Pieces as wide as the level and as high as the pattern buffer reaches.
    const uint32_t blocks_x = static_cast<uint32_t>(dim.columns(t->vk_img.width));
    const uint32_t rows = static_cast<uint32_t>(kPatternBytes / (uint64_t{blocks_x} * blk_bytes));
    if (rows == 0) return;
    LegacyExclusive legacy(kExTexCreate);
    std::lock_guard init_lock(g_init_mtx);
    for (uint32_t y = 0; y < t->vk_img.height; y += rows * dim.height) {
        VkBufferImageCopy c{};
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};  // the first layer of an array says enough
        c.imageOffset = {0, static_cast<int32_t>(y), 0};
        c.imageExtent = {t->vk_img.width, std::min(rows * dim.height, t->vk_img.height - y), 1};
        init_image_upload_locked(t->vk_img.image, VK_IMAGE_ASPECT_COLOR_BIT, t->vk_img.mip_levels, t->vk_img.array_layers,
                                 layout_now(t->vk_img), tex_home_layout(t), src, c);
    }
    g_marked.fetch_add(1, std::memory_order_relaxed);
}

std::mutex g_history_mtx;  // a leaf
HistoryCheck g_history MLR_GUARDED_BY(g_history_mtx);
HistoryCheck::Seen g_history_seen MLR_GUARDED_BY(g_history_mtx);
std::unordered_set<uint64_t> g_history_images MLR_GUARDED_BY(g_history_mtx);
uint64_t image_key(const MlrMTLTexture* t) { return reinterpret_cast<uint64_t>(t->vk_img.image); }
// A render pass begins with this attachment.
void note_target(const MlrMTLTexture* t, bool depth) {
    const uint64_t f = g_present_count.load(std::memory_order_relaxed);
    std::lock_guard lock(g_history_mtx);
    g_history.write(image_key(t), f, t->vk_img.width, t->vk_img.height, depth);
}
// A shader is given this texture, in the frame looked at.
void note_read(const MlrMTLTexture* t, bool compute) {
    const uint64_t f = g_history_frame.load(std::memory_order_relaxed);
    if (!t || t->vk_img.image == VK_NULL_HANDLE || f != g_present_count.load(std::memory_order_relaxed)) return;
    const uint64_t area = picture_passes::g_area.load(std::memory_order_relaxed);
    constexpr uint64_t kUsageShaderWrite = 2;
    std::lock_guard lock(g_history_mtx);
    g_history.read(image_key(t), f, area, g_history_seen);
    if (compute && (t->usage & kUsageShaderWrite) && uint64_t{t->vk_img.width} * t->vk_img.height * 4 >= area && g_history_images.size() < 256) {
        g_history_images.insert(image_key(t));
    }
}
// useResource(s): textures a shader reaches through an argument buffer. Buffers and heaps are none of ours.
void on_use(void* const* res, uint64_t n, uint64_t usage, bool compute) {
    if (__builtin_expect(g_history_frame.load(std::memory_order_relaxed) == 0, 1) || !res) return;
    constexpr uint64_t kRead = 1, kSample = 4;
    if ((usage & (kRead | kSample)) == 0) return;
    for (uint64_t i = 0; i < n; ++i) {
        if (res[i] && objc::object_class(res[i]) == g_cls_texture) note_read(static_cast<const MlrMTLTexture*>(res[i]), compute);
    }
}

// How many of the largest levels nobody wrote, for the textures count_fill looks at.
struct TopLevels {
    uint32_t textures = 0, by[4]{} /* 1, 2, 3, more */, lower_missing = 0;
    uint32_t most = 0, small = 0;  // the most of one texture; textures whose largest written level is below 256 texels
};
TopLevels top_levels(uint32_t settle) {
    TopLevels out;
    const uint32_t f = tex_hist::frame_now();
    std::lock_guard lock(tex_hist::g_mtx);
    for (const auto& [key, im] : tex_hist::g_imgs) {
        if (!im.seen_create || !im.sampled_only || im.mips < 2 || f - im.born < settle) continue;
        const uint32_t n = std::min(im.mips, tex_hist::kLevels);
        uint32_t top = 0;
        while (top < n && im.lv[top].n == 0) ++top;
        ++out.textures;
        if (top == n) continue;  // nothing written yet: "empty" of check=textures
        for (uint32_t m = top; m < n; ++m) {
            if (im.lv[m].n == 0) {
                ++out.lower_missing;
                break;
            }
        }
        if (top == 0) continue;
        ++out.by[std::min(top, 4u) - 1];
        out.most = std::max(out.most, top);
        out.small += (std::max(im.w, im.h) >> top) < 256;
    }
    return out;
}

void say_events() {
    constexpr auto r = std::memory_order_relaxed;
    using ull = unsigned long long;
    char text[trace::kMaxText + 1];
    std::snprintf(text, sizeof(text), "stage=render check=events shared_waits=%llu early=%llu cpu_late=%llu waits=%llu signals=%llu "
                  "order=%s shared_order=%s stood=%llu cuts=%llu forced=%llu", static_cast<ull>(ev_order::g_waits.load(r)),
                  static_cast<ull>(ev_order::g_waits_early.load(r)), static_cast<ull>(ev_order::g_cpu_late.load(r)),
                  static_cast<ull>(ev_order::g_plain_waits.load(r)), static_cast<ull>(ev_order::g_plain_signals.load(r)),
                  !mtl_events::on() ? "off" : mtl_events::g_given_up.load(r) ? "given_up" : "on",
                  mtl_events::shared_on() ? "on" : "off", static_cast<ull>(mtl_events::g_run_stood.load(r)),
                  static_cast<ull>(mtl_events::g_run_cuts.load(r)), static_cast<ull>(mtl_events::g_stat_forced.load(r)));
    trace::periodic(LogLevel::Info, text);
}
void say_top_levels() {
    constexpr auto r = std::memory_order_relaxed;
    using ull = unsigned long long;
    const TopLevels t = top_levels(300);
    char text[trace::kMaxText + 1];
    std::snprintf(text, sizeof(text), "stage=render check=top_levels textures=%u top1=%u top2=%u top3=%u more=%u most=%u under_256=%u "
                  "lower_missing=%u refused_region=%llu refused_pitch=%llu refused_level=%llu marked=%llu", t.textures, t.by[0], t.by[1], t.by[2],
                  t.by[3], t.most, t.small, t.lower_missing, static_cast<ull>(g_refused_region.load(r)),
                  static_cast<ull>(g_refused_pitch.load(r)), static_cast<ull>(g_refused_level.load(r)),
                  static_cast<ull>(g_marked.load(r)));
    trace::periodic(LogLevel::Info, text);
}

void say_history(uint64_t frame) {
    HistoryCheck::Seen s;
    size_t images = 0;
    {
        std::lock_guard lock(g_history_mtx);
        s = std::exchange(g_history_seen, {});
        images = g_history_images.size();
        g_history_images.clear();
    }
    char text[trace::kMaxText + 1];
    std::snprintf(text, sizeof(text), "stage=render check=history frame=%llu same=%u prev=%u prev_full=%u prev_depth=%u older=%u "
                  "largest=%ux%u compute_images=%zu", static_cast<unsigned long long>(frame), s.same, s.prev, s.prev_full,
                  s.prev_depth, s.older, s.w, s.h, images);
    trace::periodic(LogLevel::Info, text);
}

void ask_for_light() {
    static const int64_t s_every = period_ns("MACHLATOR_LIGHT_CHECK");
    static int64_t s_next = 0;
    static uint32_t s_left = 10;
    if (s_every == 0 || s_left == 0) return;
    const int64_t now = mono_now_ns();
    if (now < s_next) return;
    if (s_next != 0) {
        if (!frame_probe::request_auto(frame_probe::kLight, 1)) return;  // another probe is under way: at a later present
        --s_left;
    }
    s_next = now + s_every;
}

// At each present (one thread at a time), its number already counted.
void on_present() {
    if (trace::on()) ask_for_light();
    if (every_ns() == 0 || !trace::on()) return;
    g_history_on.store(true, std::memory_order_relaxed);
    if (const uint64_t looked = g_history_frame.exchange(0, std::memory_order_relaxed)) say_history(looked);
    static int64_t s_next = 0;
    const int64_t now = mono_now_ns();
    if (now < s_next) return;
    if (s_next != 0) {
        say_events();
        say_top_levels();
        g_history_frame.store(g_present_count.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
    s_next = now + every_ns();
}
}  // namespace render_check
