// metal_runtime.cpp, part: what the render passes could share and what they work out for nothing, counted for the lines
// check=gpu_joins, gpu_depth and gpu_stores (runtime/game/perf_report.hpp). Included by metal_runtime.cpp inside its anonymous
// namespace, before the render encoder. Counts only, a few additions for each pass and each change of a pipeline state;
// nothing that is recorded depends on it.

namespace pass_count {

std::atomic<uint64_t> g_next[static_cast<size_t>(pass_facts::Next::kCount)]{};
std::atomic<uint64_t> g_empty{0}, g_cleared{0}, g_folds{0};
// Passes without a colour attachment, with their draws and the vertices of the direct ones.
std::atomic<uint64_t> g_depth_passes{0}, g_depth_draws{0}, g_depth_verts{0};
// ... those of them drawn without a fragment stage by a vertex function with outputs for one, and how many outputs that is.
std::atomic<uint64_t> g_unread_draws{0}, g_unread_verts{0}, g_unread_outputs{0};

// At the beginning of a pass, everything of it known. `follows`: nothing was recorded since the pass before it.
template <class Attachments, class Views>
void begin(MlrMTLRenderCommandEncoder* enc, const Attachments& ads, const Views& views, bool special, bool follows) {
    pass_facts::Pass p;
    for (size_t i = 0; i < ads.size(); ++i) {
        const VkAttachmentDescription& ad = ads[i];
        const bool ds = vk_format_is_depth(ad.format), has_d = !ds || vk_format_has_depth(ad.format);
        const bool has_s = ds && vk_format_has_stencil(ad.format);
        p.add(reinterpret_cast<uint64_t>(views[i]),
              (!has_d || ad.loadOp == VK_ATTACHMENT_LOAD_OP_LOAD) && (!has_s || ad.stencilLoadOp == VK_ATTACHMENT_LOAD_OP_LOAD),
              (has_d && ad.loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR) || (has_s && ad.stencilLoadOp == VK_ATTACHMENT_LOAD_OP_CLEAR),
              (!has_d || ad.storeOp == VK_ATTACHMENT_STORE_OP_STORE) && (!has_s || ad.stencilStoreOp == VK_ATTACHMENT_STORE_OP_STORE));
    }
    p.special = special;
    uint64_t h = 1469598103934665603ULL;
    const auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ULL; };
    for (const uint32_t k : enc->active_sig.key()) mix(k);
    const VkRect2D& a = enc->join_area;
    mix(static_cast<uint32_t>(a.offset.x) | static_cast<uint64_t>(static_cast<uint32_t>(a.offset.y)) << 32);
    mix(a.extent.width | static_cast<uint64_t>(a.extent.height) << 32);
    mix(enc->join_layers);
    p.shape = h;
    const pass_facts::Pass& before = enc->cmd_buf->last_pass;
    g_next[static_cast<size_t>(pass_facts::next(before, p, follows))].fetch_add(1, std::memory_order_relaxed);
    if (pass_facts::folds(before, p, follows)) g_folds.fetch_add(1, std::memory_order_relaxed);
    enc->facts = p;
}

// The draws since the last change of the pipeline state belong to that one.
void close_state(MlrMTLRenderCommandEncoder* enc) {
    if (enc->unread_outputs) {
        const uint64_t verts = enc->prof_verts - enc->unread_from_verts;
        g_unread_draws.fetch_add(enc->prof_draws - enc->unread_from_draws, std::memory_order_relaxed);
        g_unread_verts.fetch_add(verts, std::memory_order_relaxed);
        g_unread_outputs.fetch_add(verts * enc->unread_outputs, std::memory_order_relaxed);
        enc->unread_outputs = 0;
    }
}
void set_state(MlrMTLRenderCommandEncoder* enc, const MlrMTLRenderPipelineState* pso) {
    close_state(enc);
    // The same question as graphics_pipeline's depth_only_pipeline: does this pipeline go without a fragment stage?
    if (enc->active_sig.ds == VK_FORMAT_UNDEFINED || enc->active_sig.color_count() != 0 || !pso->vertex_fn) return;
    if (!g_debug_opts.depth_only_no_fs || !pso->rasterization_enabled || pso->blend.alpha_to_coverage) return;
    if (pso->fragment_fn && !pso->fragment_fn->frag_no_effects) return;
    enc->unread_outputs = static_cast<uint8_t>(std::popcount(pso->vertex_fn->vert_output_mask));
    enc->unread_from_draws = enc->prof_draws;
    enc->unread_from_verts = enc->prof_verts;
}

// At the end of a pass (not of a sub-encoder), its draws added up.
void end(MlrMTLRenderCommandEncoder* enc) {
    pass_facts::Pass& p = enc->facts;
    if (p.n == 0) return;
    p.draws = enc->prof_draws;
    if (p.draws == 0) (p.cleared ? g_cleared : g_empty).fetch_add(1, std::memory_order_relaxed);
    if (enc->active_sig.ds != VK_FORMAT_UNDEFINED && enc->active_sig.color_count() == 0 && p.draws) {
        g_depth_passes.fetch_add(1, std::memory_order_relaxed);
        g_depth_draws.fetch_add(enc->prof_draws, std::memory_order_relaxed);
        g_depth_verts.fetch_add(enc->prof_verts, std::memory_order_relaxed);
    }
    enc->cmd_buf->last_pass = p;
}

}  // namespace pass_count
