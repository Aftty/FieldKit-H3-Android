// metal_runtime.cpp, part: GPU time of each pass, dispatch and blit encoder of one frame in kEvery (core/gpu_units.hpp says what
// becomes of it), and what the render passes load and store.
// Included by metal_runtime.cpp inside its anonymous namespace, at this point of the file: one translation unit,
// so everything above in metal_runtime.cpp and its earlier parts is visible here (docs/runtime-audit.md,
// phase 5: split without changing the compiled code).
//
// MACHLATOR_GPU_PASS_CHECK=1: on, one frame in 16; a larger number: one frame in so many. Off by default, and then a command
// buffer without `gpu_marks` costs one test of a pointer at each unit. Apart from the launcher's performance diagnostics
// (g_perf_diag, breadcrumb()), which also turn on much text and would change what is measured.
//
// A timestamp behind the bottom of the pipe makes Turnip wait until the GPU is idle (tu_CmdWriteTimestamp2 emits a WFI), so the
// units of a measured frame do not overlap: its span can be longer than that of the frames between. Nothing waits on the CPU.
namespace gpu_detail {  // MACHLATOR_GPU_DETAIL: 1 = what the measured dispatches and draws are made of, split = and each timed alone
enum class Mode : uint8_t { kOff, kOn, kSplit };
Mode mode() {
    static const Mode s_mode = [] {
        const char* e = std::getenv("MACHLATOR_GPU_DETAIL");
        return e && std::strcmp(e, "1") == 0 ? Mode::kOn : e && std::strcmp(e, "split") == 0 ? Mode::kSplit : Mode::kOff;
    }();
    return s_mode;
}
bool on() { return mode() != Mode::kOff; }
bool split() { return mode() == Mode::kSplit; }
// metal_runtime_diag_gpu_detail.inl; in measured command buffers only.
void note_dispatch(MlrMTLComputeCommandEncoder* enc, const MTLSize& groups, const MTLSize& tg);
void note_pass(MlrMTLCommandBuffer* cb, MlrMTLTexture* const* targets, size_t n);
void add_draws(MlrMTLRenderCommandEncoder* enc);
void look_up(GpuMarks& marks);  // the game's tables, as the GPU will find them
perf::GpuOptions options();
}  // namespace gpu_detail

namespace gpu_pass {
constexpr uint32_t kSlots = 16384;    // a frame of 300 units takes 600
constexpr size_t kMaxUnits = 2048;    // of one command buffer
uint32_t g_every = 0;                 // 0 = off
VkQueryPool g_pool = VK_NULL_HANDLE;  // null with g_every != 0: no timestamps on this queue
double g_period_ns = 1.0;
uint64_t g_mask = ~0ULL;
std::atomic<uint32_t> g_next{0};

std::mutex g_mtx;
std::unordered_map<uint64_t, std::unique_ptr<GpuMarks>> g_submitted MLR_GUARDED_BY(g_mtx);  // by submit_seq
std::vector<perf::GpuBuffer> g_frame MLR_GUARDED_BY(g_mtx);                                 // the one being put together
bool g_frame_whole MLR_GUARDED_BY(g_mtx) = true;  // none of its buffers is missing
uint64_t g_frame_no MLR_GUARDED_BY(g_mtx) = 0;
uint64_t g_closed_no MLR_GUARDED_BY(g_mtx) = 0;  // the last one summed up
uint64_t g_frame_t0 MLR_GUARDED_BY(g_mtx) = 0;
perf::GpuFrames g_sum MLR_GUARDED_BY(g_mtx);
std::vector<perf::DetailBuffer> g_detail_frame MLR_GUARDED_BY(g_mtx);  // of g_frame's buffers, one each (MACHLATOR_GPU_DETAIL)
perf::GpuDetails g_detail_sum MLR_GUARDED_BY(g_mtx);

bool timestamps(double& period_ns, uint64_t& mask) {
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(g_vk->physical_device(), &props);
    uint32_t n = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(g_vk->physical_device(), &n, nullptr);
    std::vector<VkQueueFamilyProperties> qf(n);
    vkGetPhysicalDeviceQueueFamilyProperties(g_vk->physical_device(), &n, qf.data());
    const uint32_t fam = g_vk->graphics_queue_family();
    const uint32_t bits = fam < n ? qf[fam].timestampValidBits : 0;
    if (bits == 0 || props.limits.timestampPeriod <= 0.0f) return false;
    period_ns = props.limits.timestampPeriod;
    mask = bits >= 64 ? ~0ULL : ((1ULL << bits) - 1);
    return true;
}

// Once, with the device.
void init(VkDevice dev) {
    const char* v = std::getenv("MACHLATOR_GPU_PASS_CHECK");
    long n = v ? std::strtol(v, nullptr, 10) : 0;
    if (n <= 0 && gpu_detail::on()) n = 1;  // which looks at measured frames
    if (n <= 0) return;
    g_every = n == 1 ? 16 : static_cast<uint32_t>(std::min(n, 100000L));
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = kSlots;
    if (!timestamps(g_period_ns, g_mask) || vkCreateQueryPool(dev, &qci, nullptr, &g_pool) != VK_SUCCESS) g_pool = VK_NULL_HANDLE;
    MLR_LOGI(kTag, "GPU pass check: %s, one frame in %u", g_pool ? "on" : "no timestamps on this queue", g_every);
}

// Records a timestamp into `cmd` (outside a render pass). The place in `marks.slots`.
uint32_t mark(GpuMarks& marks, VkCommandBuffer cmd) {
    const uint32_t at = g_next.fetch_add(1, std::memory_order_relaxed), slot = at % kSlots;
    if (marks.slots.empty()) marks.first_at = at;
    vkCmdResetQueryPool(cmd, g_pool, slot, 1);
    vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_pool, slot);
    marks.slots.push_back(slot);
    return static_cast<uint32_t>(marks.slots.size() - 1);
}

// A command buffer was made and its first barrier recorded.
void on_new(MlrMTLCommandBuffer* cb) {
    if (__builtin_expect(g_pool == VK_NULL_HANDLE, 1)) return;
    const uint64_t frame = g_present_count.load(std::memory_order_relaxed);
    if (frame == 0 || frame % g_every != 0) return;
    cb->gpu_marks = new GpuMarks;
    cb->gpu_marks->frame = frame;
    mark(*cb->gpu_marks, cb->cmd.raw);
}
// One that dies without being submitted.
void drop(MlrMTLCommandBuffer* cb) { delete std::exchange(cb->gpu_marks, nullptr); }

// The caller has recorded the barriers the unit needs and holds the target's RecGuard; `cmd.raw`: a barrier still owed stays so.
perf::GpuUnit* begin(MlrMTLCommandBuffer* cb, perf::UnitKind kind) {
    GpuMarks& m = *cb->gpu_marks;
    if (m.open) return nullptr;
    if (m.units.size() >= kMaxUnits) {
        m.full = true;
        return nullptr;
    }
    GpuMarks::Unit u;
    u.unit.kind = kind;
    u.unit.chunk = cb->chunk_n;
    u.begin = mark(m, cb->cmd.raw);
    m.units.push_back(u);
    m.open = true;
    return &m.units.back().unit;
}
void end(MlrMTLCommandBuffer* cb) {
    GpuMarks& m = *cb->gpu_marks;
    if (!m.open) return;
    cb->cmd.end_pass();  // left open for the next encoder (pass_join), which did not go on with it
    m.open = false;
    m.units.back().unit.empty = (cb->cmd.untaken & CmdHandle::kNoCopy) != 0;
    cb->cmd.untaken &= static_cast<uint8_t>(~CmdHandle::kNoCopy);
    m.units.back().end = mark(m, cb->cmd.raw);
}
void end_open(MlrMTLCommandBuffer* cb) {
    if (__builtin_expect(cb->gpu_marks != nullptr, 0)) end(cb);
}

uint64_t id_of(const MlrMTLFunction* fn) {
    uint64_t id = 0;
    for (size_t i = 0; fn && i < 6; ++i) id = id << 8 | fn->meta.hash[i];
    return id;
}

void pass_begin(MlrMTLCommandBuffer* cb, uint32_t colours, bool depth, uint32_t w, uint32_t h) {
    if (__builtin_expect(cb->gpu_marks == nullptr, 1)) return;
    static_cast<void>(static_cast<VkCommandBuffer>(cb->cmd));  // the barrier the last compute encoder owes is not the pass's
    end(cb);
    if (perf::GpuUnit* const u = begin(cb, perf::UnitKind::kPass)) {
        u->colours = static_cast<uint8_t>(colours);
        u->depth = depth;
        u->w = w;
        u->h = h;
    }
}
void pass_end(MlrMTLCommandBuffer* cb, uint32_t draws, const MlrMTLFunction* last_fragment) {
    if (__builtin_expect(cb->gpu_marks == nullptr, 1)) return;
    if (cb->gpu_marks->open) {
        perf::GpuUnit& u = cb->gpu_marks->units.back().unit;
        u.draws += draws;
        u.id = u.draws <= 4 ? id_of(last_fragment) : 0;
    }
    if (!cb->cmd.left_open) end(cb);  // else the encoders that go on with the pass are part of the unit
}

// Around a dispatch, behind its barrier. The dispatches of a concurrent encoder overlap: they are one unit, up to its end.
void dispatch_begin(MlrMTLComputeCommandEncoder* enc) {
    MlrMTLCommandBuffer* const cb = enc->cmd_buf;
    if (__builtin_expect(cb->gpu_marks == nullptr, 1)) return;
    GpuMarks& m = *cb->gpu_marks;
    if (m.open && enc->concurrent && !gpu_detail::split() && m.units.back().unit.kind == perf::UnitKind::kDispatch) return;
    end(cb);
    const bool went_on = std::exchange(m.went_on, false);
    if (perf::GpuUnit* const u = begin(cb, perf::UnitKind::kDispatch)) {
        u->first = std::exchange(m.encoder, enc) != enc;
        u->joined = went_on;
        u->concurrent = enc->concurrent;
    }
}
void dispatch_end(MlrMTLComputeCommandEncoder* enc, const MTLSize& groups, const MTLSize& tg) {  // groups 0: they are in a buffer
    MlrMTLCommandBuffer* const cb = enc->cmd_buf;
    if (__builtin_expect(cb->gpu_marks == nullptr, 1)) return;
    if (gpu_detail::on()) gpu_detail::note_dispatch(enc, groups, tg);
    if (!cb->gpu_marks->open) return;
    const uint64_t w = groups.width * tg.width, h = groups.height * tg.height * groups.depth * tg.depth;
    perf::GpuUnit& u = cb->gpu_marks->units.back().unit;
    ++u.draws;
    // Of several the one with the most threads names the unit.
    if (u.draws == 1 || w * h > uint64_t{u.w} * u.h) {
        u.w = static_cast<uint32_t>(std::min<uint64_t>(w, UINT32_MAX));
        u.h = static_cast<uint32_t>(std::min<uint64_t>(h, UINT32_MAX));
        u.id = id_of(enc->active_pso ? enc->active_pso->fn : nullptr);
    }
    if (!enc->concurrent || gpu_detail::split()) end(cb);
}

void copies_begin(MlrMTLCommandBuffer* cb) {
    if (__builtin_expect(cb->gpu_marks == nullptr, 1)) return;
    end(cb);
    if (begin(cb, perf::UnitKind::kCopy)) cb->cmd.untaken |= CmdHandle::kNoCopy;
}

// What was recorded since the last unit was one of this kind (the engines of MetalFX, the present).
void since_last(MlrMTLCommandBuffer* cb, perf::UnitKind kind, uint32_t w, uint32_t h) {
    if (__builtin_expect(cb->gpu_marks == nullptr, 1)) return;
    end(cb);
    GpuMarks& m = *cb->gpu_marks;
    if (m.units.size() >= kMaxUnits) {
        m.full = true;
        return;
    }
    GpuMarks::Unit u;
    u.unit.kind = kind;
    u.unit.chunk = cb->chunk_n;
    u.unit.w = w;
    u.unit.h = h;
    u.begin = static_cast<uint32_t>(m.slots.size() - 1);  // the end of the last one, or the buffer's start
    u.end = mark(m, cb->cmd);
    m.units.push_back(u);
}

// Before the vkEndCommandBuffer of the last part.
void on_end(MlrMTLCommandBuffer* cb) {
    if (__builtin_expect(cb->gpu_marks == nullptr, 1)) return;
    end(cb);
    mark(*cb->gpu_marks, cb->cmd);
    if (gpu_detail::on()) gpu_detail::look_up(*cb->gpu_marks);
}

// The buffer got its number and is about to be submitted.
void on_submit(MlrMTLCommandBuffer* cb) {
    if (__builtin_expect(cb->gpu_marks == nullptr, 1)) return;
    std::lock_guard lock(g_mtx);
    if (g_submitted.size() >= 1024) {  // their completions never came
        g_sum.lost(perf::GpuLoss::kUnread, g_submitted.size());
        g_submitted.clear();
        g_frame_whole = false;
    }
    g_submitted[cb->submit_seq].reset(std::exchange(cb->gpu_marks, nullptr));
}

void close_frame_locked() MLR_REQUIRES(g_mtx) {
    const uint64_t size = g_drawable_size.load(std::memory_order_relaxed);
    const bool counted = g_sum.add(g_frame, static_cast<uint32_t>(size >> 32), static_cast<uint32_t>(size), g_frame_whole);
    if (counted && gpu_detail::on()) g_detail_sum.add(g_detail_frame, g_frame);  // the same frames as the times
    g_detail_frame.clear();
    g_frame.clear();
    g_frame_whole = true;
    g_closed_no = g_frame_no;
}

// Completion thread, after the command buffer's fence signalled.
void on_done(uint64_t submit_seq) {
    if (__builtin_expect(g_pool == VK_NULL_HANDLE, 1)) return;
    std::lock_guard lock(g_mtx);
    const auto it = g_submitted.find(submit_seq);
    if (it == g_submitted.end()) return;
    const std::unique_ptr<GpuMarks> m = std::move(it->second);
    g_submitted.erase(it);
    if (!g_frame.empty() && m->frame > g_frame_no) close_frame_locked();
    if (m->frame <= g_closed_no || (!g_frame.empty() && m->frame < g_frame_no)) return g_sum.lost(perf::GpuLoss::kLate);
    std::vector<uint64_t> at(m->slots.size());
    perf::GpuLoss loss = perf::GpuLoss::kNone;
    if (m->full) loss = perf::GpuLoss::kUnits;
    // A slot that went to a later buffer can hold that one's time already, and says it is available.
    else if (at.size() < 2 || g_next.load(std::memory_order_relaxed) - m->first_at > kSlots) loss = perf::GpuLoss::kSlots;
    for (size_t i = 0; loss == perf::GpuLoss::kNone && i < at.size(); ++i) {
        uint64_t got[2] = {};
        if (vkGetQueryPoolResults(g_vk->device(), g_pool, m->slots[i], 1, sizeof(got), got, sizeof(got),
                                  VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) != VK_SUCCESS || got[1] == 0) {
            loss = perf::GpuLoss::kUnread;
        }
        at[i] = got[0] & g_mask;
    }
    if (g_frame.empty()) {
        g_frame_no = m->frame;
        g_frame_t0 = at.empty() ? 0 : at.front();
    }
    if (loss != perf::GpuLoss::kNone) {  // the frame's time without this buffer would look like a short frame
        g_sum.lost(loss);
        g_frame_whole = false;
        g_frame.emplace_back();
        g_detail_frame.emplace_back();
        return;
    }
    const auto ns = [&at, t0 = g_frame_t0](uint32_t i) { return static_cast<double>((at[i] - t0) & g_mask) * g_period_ns; };
    perf::GpuBuffer b;
    b.begin_ns = ns(0);
    b.end_ns = ns(static_cast<uint32_t>(at.size() - 1));
    b.repeats = m->repeats;
    b.units.reserve(m->units.size());
    std::vector<uint32_t> place(m->units.size(), perf::DetailDispatch::kNoUnit);  // in b.units
    for (size_t i = 0; i < m->units.size(); ++i) {
        GpuMarks::Unit& u = m->units[i];
        if (u.end == 0) continue;  // never ended
        u.unit.begin_ns = ns(u.begin);
        u.unit.end_ns = ns(u.end);
        place[i] = static_cast<uint32_t>(b.units.size());
        b.units.push_back(u.unit);
    }
    const auto placed = [&place](uint32_t& unit) { unit = unit < place.size() ? place[unit] : perf::DetailDispatch::kNoUnit; };
    for (perf::DetailDispatch& d : m->detail.dispatches) placed(d.unit);
    for (perf::DetailPass& p : m->detail.passes) placed(p.unit);
    g_frame.push_back(std::move(b));
    g_detail_frame.push_back(std::move(m->detail));
}

// `detail`: of the very same frames.
perf::GpuReport take(perf::GpuDetail* detail) {
    perf::GpuReport out;
    if (detail) *detail = {};
    if (g_every == 0) return out;
    if (g_pool != VK_NULL_HANDLE) {
        std::lock_guard lock(g_mtx);
        // Nothing more comes for a frame this old.
        if (!g_frame.empty() && g_present_count.load(std::memory_order_relaxed) > g_frame_no + 8) close_frame_locked();
        out = g_sum.take();
        perf::GpuDetail d = g_detail_sum.take();
        if (detail) *detail = std::move(d);
    }
    if (detail) detail->on = gpu_detail::on(), detail->split = gpu_detail::split();
    out.state = g_pool != VK_NULL_HANDLE ? perf::GpuReport::State::kOn : perf::GpuReport::State::kUnsupported;
    out.every = g_every;
    return out;
}
}  // namespace gpu_pass

// `cb`'s last command is a barrier that puts everything before everything behind it.
void note_behind_all(MlrMTLCommandBuffer* cb) {
    if (spare_barriers() || cb->gpu_marks) cb->cmd.untaken |= CmdHandle::kBehindAll;
}
// Is it still? Asked in front of a wide barrier, before the handle is taken.
bool repeats_barrier(MlrMTLCommandBuffer* cb) {
    if (__builtin_expect((cb->cmd.untaken & CmdHandle::kBehindAll) == 0, 1)) return false;
    if (cb->gpu_marks) ++cb->gpu_marks->repeats;
    return true;
}

// Bytes of the attachments the render passes load, clear, keep and drop: area x texel, uncompressed, each once. What the GPU
// really moves (compression, overdraw, textures it samples) no counter here says.
namespace pass_bytes {
std::atomic<uint64_t> g_load{0}, g_clear{0}, g_store{0}, g_drop{0}, g_late{0}, g_late_kept{0}, g_late_drop{0}, g_copied{0};

uint64_t texel(VkFormat f) {
    uint32_t bytes = 0;
    TextureBlock dim;
    vk_format_block_info(f, bytes, dim);
    return bytes;
}
void copied(uint64_t bytes) { g_copied.fetch_add(bytes, std::memory_order_relaxed); }
void copied(VkFormat f, const VkExtent3D& e, uint32_t layers = 1) {
    uint32_t bytes = 0;
    TextureBlock dim;
    vk_format_block_info(f, bytes, dim);
    copied(uint64_t{(e.width + dim.width - 1) / dim.width} * ((e.height + dim.height - 1) / dim.height) * e.depth * layers * bytes);
}
// Stored because the game names the store action only when the pass ends (MTLStoreActionUnknown).
// `slot`: the colour attachment, or the last one for depth.
void late(MlrMTLRenderCommandEncoder* enc, uint32_t slot, VkFormat f, const VkExtent2D& area, uint32_t layers) {
    const uint64_t bytes = uint64_t{area.width} * area.height * std::max(1u, layers) * texel(f);
    g_late.fetch_add(bytes, std::memory_order_relaxed);
    enc->late_bytes[slot] = bytes;
}
// The game names it. The pass has begun: what is stored stays as it is, this only says what tiles would have had to write.
void named(MlrMTLRenderCommandEncoder* enc, uint64_t slot, uint64_t action) {
    if (!enc || slot >= std::size(enc->late_bytes) || action == 4) return;
    (action == 0 ? g_late_drop : g_late_kept).fetch_add(std::exchange(enc->late_bytes[slot], 0), std::memory_order_relaxed);
}
template <class Attachments>
void pass(const Attachments& ads, const VkExtent2D& area, uint32_t layers) {
    constexpr auto r = std::memory_order_relaxed;
    uint64_t load = 0, clear = 0, store = 0, drop = 0;
    for (const VkAttachmentDescription& ad : ads) {
        const bool depth = vk_format_has_depth(ad.format);
        const bool ds = depth || ad.format == VK_FORMAT_S8_UINT;
        const uint64_t bytes = uint64_t{area.width} * area.height * std::max(1u, layers) * texel(ad.format);
        const VkAttachmentLoadOp in = ds && !depth ? ad.stencilLoadOp : ad.loadOp;
        const VkAttachmentStoreOp out = ds && !depth ? ad.stencilStoreOp : ad.storeOp;
        if (in == VK_ATTACHMENT_LOAD_OP_LOAD) load += bytes;
        if (in == VK_ATTACHMENT_LOAD_OP_CLEAR) clear += bytes;
        (out == VK_ATTACHMENT_STORE_OP_STORE ? store : drop) += bytes;
    }
    g_load.fetch_add(load, r);
    g_clear.fetch_add(clear, r);
    g_store.fetch_add(store, r);
    g_drop.fetch_add(drop, r);
}
}  // namespace pass_bytes
