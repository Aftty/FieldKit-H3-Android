// metal_runtime.cpp, part: MACHLATOR_GPU_DETAIL (core/gpu_detail.hpp says what becomes of it). Included by metal_runtime.cpp
// behind the reflection part, whose air_of() it needs, so the anonymous namespace is opened again here; what the recording
// parts call is declared in metal_runtime_diag_gpu_pass.inl. Looks at the frames gpu_pass measures and at no others, and
// changes nothing that is recorded, but for `split`: gpu_pass then times every dispatch of a concurrent encoder alone, which
// makes them wait for each other.
namespace {
namespace gpu_detail {
std::mutex g_mtx;  // GpuMarks::detail and asks; taken before g_buf_range_mtx and g_bindless_mtx

// `known` false: its AIR is not there (a function made from source), so what is bound is listed and not what it takes.
struct Kernel {
    KernelImages images;
    KernelPaths paths;
    bool known = false;
};
const Kernel& kernel_of_locked(MlrMTLFunction* fn) MLR_REQUIRES(g_mtx) {
    static std::unordered_map<uint64_t, Kernel> s_kernels;  // an entry stays where it is: GpuMarks::Asks points to its paths
    const auto [it, fresh] = s_kernels.try_emplace(gpu_pass::id_of(fn));
    if (!fresh) return it->second;
    Kernel& k = it->second;
    MetallibFunction tmp;
    const MetallibFunction* const src = reflect::air_of(fn, tmp);
    air::AirModule mod;
    std::string err;
    k.known = src && air::decode_air_module(*src, mod, err);
    if (!k.known) return k;
    k.images = kernel_images(mod.param_meta, kMaxStageTextures);
    if (air::inline_module_functions(mod, *src, err)) {
        k.paths = kernel_paths(mod);
    } else {  // a call that is not understood may take any texture
        k.paths.open = 1;
        k.paths.loose = true;
    }
    return k;
}

perf::DetailImage::Packed packed(const MlrMTLTexture* t) {
    const PFN_vkGetImageSubresourceLayout2EXT get = g_vk->get_image_layout2();
    if (!get || t->vk_img.image == VK_NULL_HANDLE) return perf::DetailImage::kUnknown;
    VkImageCompressionPropertiesEXT cp{VK_STRUCTURE_TYPE_IMAGE_COMPRESSION_PROPERTIES_EXT};
    VkSubresourceLayout2EXT layout{VK_STRUCTURE_TYPE_SUBRESOURCE_LAYOUT_2_EXT};
    layout.pNext = &cp;
    VkImageSubresource2EXT sub{VK_STRUCTURE_TYPE_IMAGE_SUBRESOURCE_2_EXT};
    const VkFormat f = t->vk_img.format;
    sub.imageSubresource.aspectMask = vk_format_has_depth(f)    ? VK_IMAGE_ASPECT_DEPTH_BIT
                                      : f == VK_FORMAT_S8_UINT ? VK_IMAGE_ASPECT_STENCIL_BIT
                                                                : VK_IMAGE_ASPECT_COLOR_BIT;
    get(g_vk->device(), t->vk_img.image, &sub, &layout);
    return cp.imageCompressionFlags & VK_IMAGE_COMPRESSION_DISABLED_EXT ? perf::DetailImage::kNo : perf::DetailImage::kYes;
}

uint32_t clip(uint64_t v) { return static_cast<uint32_t>(std::min<uint64_t>(v, UINT32_MAX)); }

// The texture `id` names goes to the dispatch's list, or its absence is counted.
void list_locked(perf::DetailDispatch& d, uint64_t id, perf::DetailImage::Access access) MLR_REQUIRES(g_bindless_mtx) {
    const SlotDiag* const s = slot_diag_locked(id);
    const MlrMTLTexture* const t = s && s->state == 1 ? s->obj : nullptr;
    if (!t) return void(++d.looked.gone);
    const uint32_t slot = static_cast<uint32_t>(id - 0x10000001ULL);
    for (perf::DetailImage& m : d.images) {  // the same one by two ways
        if (m.slot != slot) continue;
        if (m.access != access) m.access = perf::DetailImage::kReadWrite;
        return;
    }
    perf::DetailImage m;
    m.format = mtl_pixel_format_name(t->mtl_pixel_format);
    m.w = clip(tex_width(const_cast<MlrMTLTexture*>(t), nullptr));
    m.h = clip(tex_height(const_cast<MlrMTLTexture*>(t), nullptr));
    m.mip = t->view_base_mip;
    m.layer = t->view_base_layer;
    m.mips = t->view_levels ? t->view_levels : clip(t->mipmap_level_count);
    m.layers = t->view_layers ? t->view_layers : clip(std::max(t->array_length, t->depth));
    m.slot = slot;
    m.memory = reinterpret_cast<uint64_t>(t->vk_img.image);
    m.access = access;
    m.packed = packed(t);
    m.storage = t->storage;
    m.target = (t->usage & 4) != 0;  // MTLTextureUsageRenderTarget
    d.images.push_back(m);
}

void note_dispatch(MlrMTLComputeCommandEncoder* enc, const MTLSize& groups, const MTLSize& tg) {
    MlrMTLFunction* const fn = enc->active_pso ? enc->active_pso->fn : nullptr;
    if (!fn) return;
    GpuMarks& marks = *enc->cmd_buf->gpu_marks;
    perf::DetailDispatch d;
    d.id = gpu_pass::id_of(fn);
    const uint64_t g[3] = {tg.width, tg.height, tg.depth}, n[3] = {groups.width, groups.height, groups.depth};
    for (int i = 0; i < 3; ++i) {
        d.group[i] = clip(g[i]);
        d.threads[i] = clip(g[i] * n[i]);
    }
    d.free_waves = (g_vk->free_wave_stages() & VK_SHADER_STAGE_COMPUTE_BIT) &&
                   (fn->lanes.load(std::memory_order_relaxed) & 3) == lanes::kFree;
    if (marks.open) d.unit = static_cast<uint32_t>(marks.units.size() - 1);
    std::lock_guard lock(g_mtx);
    const Kernel& k = kernel_of_locked(fn);
    d.looked.decoded = k.known;
    d.looked.open = k.paths.open;
    d.looked.table = static_cast<uint32_t>(k.paths.images.size());
    d.looked.writes = k.paths.writes;
    KernelImages bound;
    for (uint32_t i = 0; !k.known && i < 64; ++i) {
        if (enc->cs_args.textures[i]) bound.args.push_back({i, perf::DetailImage::kBound});
    }
    {
        std::lock_guard bindless(g_bindless_mtx);
        for (const KernelImages::Arg& a : (k.known ? k.images : bound).args) {
            ++d.looked.direct;
            if (const uint32_t slot = enc->cs_args.texture(a.index)) list_locked(d, 0x10000001ULL + slot, a.access);
            else ++d.looked.empty;
        }
    }
    d.in_table = !d.looked.complete();
    if (k.known) {
        GpuMarks::Asks a;
        a.dispatch = static_cast<uint32_t>(marks.detail.dispatches.size());
        a.paths = &k.paths;
        std::memcpy(a.buffers, enc->cs_args.buffers, sizeof(a.buffers));
        marks.asks.push_back(a);
    }
    marks.detail.dispatches.push_back(std::move(d));
}

// The game fills its tables until it commits, and may use the next free part of a buffer for each dispatch: what they hold is
// read here, once, on the thread that commits.
void look_up(GpuMarks& marks) {
    std::lock_guard lock(g_mtx);
    std::vector<KernelFound> found;
    found.reserve(marks.asks.size());
    {
        std::lock_guard ranges(g_buf_range_mtx);
        uint64_t base = 0;
        BufRange* last = nullptr;
        const auto read = [&](uint64_t addr, void* to, uint32_t bytes) {
            if (!last || addr < base || addr - base > last->size || last->size - (addr - base) < bytes) {
                auto it = g_buf_ranges.upper_bound(addr);
                if (it == g_buf_ranges.begin()) return false;
                --it;
                if (addr - it->first > it->second.size || it->second.size - (addr - it->first) < bytes) return false;
                base = it->first;
                last = &it->second;
                if (!last->mapped && last->vkb) last->mapped = g_vk->map_lazily(*last->vkb);
            }
            if (!last->mapped) return false;
            std::memcpy(to, static_cast<const uint8_t*>(last->mapped) + (addr - base), bytes);
            return true;
        };
        for (const GpuMarks::Asks& a : marks.asks) found.push_back(find_images(*a.paths, a.buffers, read));
    }
    std::lock_guard bindless(g_bindless_mtx);
    for (size_t i = 0; i < found.size(); ++i) {
        perf::DetailDispatch& d = marks.detail.dispatches[marks.asks[i].dispatch];
        for (const KernelFound::Image& m : found[i].images) {
            if (m.state == KernelFound::kId) list_locked(d, m.id, m.access);
            else ++(m.state == KernelFound::kEmpty ? d.looked.empty : d.looked.unread);
        }
        d.inputs = found[i].inputs;
        d.inputs_known = found[i].inputs_known;
        d.in_table = !d.looked.complete();
    }
    marks.asks.clear();
}

void note_pass(MlrMTLCommandBuffer* cb, MlrMTLTexture* const* targets, size_t n) {
    GpuMarks& marks = *cb->gpu_marks;
    std::lock_guard lock(g_mtx);
    perf::DetailPass p;
    p.before = static_cast<uint32_t>(marks.detail.dispatches.size());
    if (marks.open) p.unit = static_cast<uint32_t>(marks.units.size() - 1);
    for (size_t i = 0; i < n; ++i) {
        if (targets[i] && targets[i]->vk_img.image != VK_NULL_HANDLE) p.images.push_back(reinterpret_cast<uint64_t>(targets[i]->vk_img.image));
    }
    marks.detail.passes.push_back(std::move(p));
}

void add_draws(MlrMTLRenderCommandEncoder* enc) {
    const bool no_colour = enc->active_sig.color_count() == 0;
    std::lock_guard lock(g_mtx);
    perf::DetailDraws& s = enc->cmd_buf->gpu_marks->detail.draws;
    const auto add = [no_colour](uint64_t (&to)[2], uint64_t v) { to[no_colour] += v; };
    add(s.draws, enc->detail.draws);
    add(s.verts, enc->detail.verts);
    add(s.cached_verts, enc->detail.cached_verts);
    add(s.cached_index_verts, enc->detail.cached_index_verts);
    add(s.pulled_verts, enc->detail.pulled_verts);
    add(s.indexed_verts, enc->detail.indexed_verts);
    add(s.large_verts, enc->detail.large_verts);
    add(s.large_index_verts, enc->detail.large_index_verts);
    enc->detail = {};
}

perf::GpuOptions options() {
    constexpr auto r = std::memory_order_relaxed;
    perf::GpuOptions o;
    if (!g_vk || g_vk->device() == VK_NULL_HANDLE) return o;
    using Waves = vk::VkContext::FreeWaves;
    const Waves w = g_vk->free_waves();
    o.waves = w == Waves::kOff ? "off" : w == Waves::kOn ? "on" : w == Waves::kOneSize ? "one_size" : "unsupported";
    using Mips = vk::VkContext::MipStorage;
    const Mips m = vk::VkContext::mip_storage();
    o.mip_storage = m == Mips::kPlain ? "plain" : m == Mips::kAll ? "all" : "other";
    const uint64_t from = uncached_buffers_from();
    o.shared_buffers = from == UINT64_MAX ? "cached" : from ? "uncached_large" : "uncached";
    const vk::VkContext::MipStorageStats& ms = g_vk->mip_storage_stats();
    for (int i = 0; i < 2; ++i) {
        o.free_functions[i] = g_stat_free_waves[i].load(r);
        o.kept_functions[i] = g_stat_kept_waves[i].load(r);
        o.mip_images[i] = ms.images[i].load(r);
        o.mip_bytes[i] = ms.bytes[i].load(r);
        o.shared_n[i] = g_stat_shared_bufs[i].load(r);
        o.shared_bytes[i] = g_stat_shared_buf_bytes[i].load(r);
    }
    o.asked = on() || w != Waves::kOff || m != Mips::kPlain || from != UINT64_MAX;
    return o;
}
}  // namespace gpu_detail
}  // namespace
