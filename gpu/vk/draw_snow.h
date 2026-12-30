// (Longshot Trinity) The Christmas event's snow on the ground, the draws' side (vk_snow.h has the rest): which draws take it, and the pipelines with it in them.
// A part of vk_draw.cpp, included once.
//
// Longshot PC makes a variant of the whole program and draws with that (vk_rt_lit.cpp). Here the snow is one more pipeline of a draw's own pipeline entry:
// the same state and the same descriptors, the program's fragment stage with the snow patched into it (coat_spirv.h), and one set more. So everything that is
// kept by the entry (draw_runs.h: 19 of 20 draws of a frame) stays as it is. The pipelines are made by the workers, two at a time, while the game draws
// with its own; each comes in over half a second. The driver's cache keeps them, so they are made once.
//
// A program that is not one of the game's lit ones takes none: it has no colour and normal of the kind to be found (coat_spirv.h refuses, it never guesses).
namespace {
struct SnowPipe {
    enum { kMaking, kReady, kNone };
    std::atomic<int> state{kMaking};
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;   // (the program's own set, then the snow's; one a program, kept)
    uint64_t since = 0;                         // (the frame it was first drawn with)
};
void SnowPipeGone::operator()(SnowPipe* k) const { delete k; }
bool snow_making(const PipeEntry* e) { return e->snow && e->snow->state.load(std::memory_order_acquire) == SnowPipe::kMaking; }
VkPipeline snow_pipeline_of(const PipeEntry* e) { return e->snow && !snow_making(e) ? e->snow->pipeline : VK_NULL_HANDLE; }
std::mutex snow_mu;
std::unordered_map<uint64_t, VkPipelineLayout> snow_layouts;   // (snow_mu; by snow_key)
std::unordered_set<uint64_t> snow_none;                        // (snow_mu: the programs that take none)
std::map<std::string, uint32_t> snow_why;                      // (snow_mu: why, how many of them each; for the log)
std::atomic<uint32_t> snow_open{0}, snow_made{0}, snow_asked{0}, snow_lost{0};
uint32_t snow_binds = 0;                                       // (the replay thread's)
constexpr uint32_t kSnowAtOnce = 1;   // (of the two workers: with both at the snow's, 10 to 70 ms each, a draw of the game's own waited for its pipeline, and one frame in thirty was late after an arrival)
std::atomic<int64_t> snow_ns{0}, snow_longest{0};   // (what the builds took since the last line of the log)
std::atomic<uint32_t> snow_built{0};
constexpr uint32_t kSnowFrames = 4;   // (for each step of its coming in)

uint64_t snow_key(const Program& p) { return (p.key * 0x9e3779b97f4a7c15ull) ^ (p.variant + 0x517cc1b727220a95ull); }

/// Whether the draw takes it: into the scene's colour, opaque or another layer of a surface already there (blended, its depth test EQUAL: a terrain's, a
/// wall's), its vertices not on bones (Link, the characters: joints at attribute 6)
bool snow_takes(const NvnState& s, const Targets& at) {
    if (!at.n || !at.depth || at.samples != VK_SAMPLE_COUNT_1_BIT || !festive::scene_sized(at.width, at.height) || !temporal_scene_format(at.color_format[0])) return false;
    if ((s.color.blend_en & 1) && s.ds.df != 3) return false;
    if (s.nvattr < 7) return true;
    switch (reinterpret_cast<const nvn_va_st*>(&s.vattr[6])->fmt) {
    case NVN_FORMAT_RGBA16UI: case NVN_FORMAT_RGBA8UI: case NVN_FORMAT_R8UI: case NVN_FORMAT_R16UI: case NVN_FORMAT_RG8UI: return false;
    default: return true;
    }
}

VkPipelineLayout snow_layout(const Program& p) {
    std::lock_guard lk(snow_mu);
    VkPipelineLayout& l = snow_layouts[snow_key(p)];
    if (l) return l;
    const VkDescriptorSetLayout sets[2] = {p.set_layout, snow::set_layout()};
    if (!sets[0] || !sets[1]) return VK_NULL_HANDLE;
    VkShaderStageFlags stages = 0;
    for (const Stage& st : p.stages) stages |= st.vk_stage;
    const VkPushConstantRange range{stages, 0, kPushSize};   // (as ensure_layout has it: what is pushed and bound with the program's own layout stands for this one)
    VkPipelineLayoutCreateInfo pi{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pi.setLayoutCount = 2, pi.pSetLayouts = sets, pi.pushConstantRangeCount = 1, pi.pPushConstantRanges = &range;
    if (vkCreatePipelineLayout(dev.device, &pi, nullptr, &l) != VK_SUCCESS) l = VK_NULL_HANDLE;
    return l;
}

/// (a worker's) The pipeline of p in this state with the snow in it: null with *none where the program takes none
VkPipeline snow_build(const Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology topo, VkPipelineLayout* layout, bool* none) {
    if (!program_cache_complete_graphics(p)) return VK_NULL_HANDLE;
    size_t fragment = p.stages.size();
    for (size_t k = 0; k < p.stages.size(); k++)
        if (p.stages[k].vk_stage == VK_SHADER_STAGE_FRAGMENT_BIT) fragment = k;
    if (fragment == p.stages.size()) return *none = true, VK_NULL_HANDLE;
    std::vector<uint32_t> code;
    if (!program_cache_stage_code(p, fragment, code)) return VK_NULL_HANDLE;   // (translated in this run: its code is read from the next start on)
    const char* why = "";
    if (!snow::patch(code, p.mesh || p.fallback, &why)) {
        std::lock_guard lk(snow_mu);
        snow_why[why]++;
        return *none = true, VK_NULL_HANDLE;
    }
    // (what build_graphics reads of a program, and its stages with the one changed)
    Program with;
    with.key = p.key, with.variant = p.variant, with.stages = p.stages, with.mesh = p.mesh, with.fallback = p.fallback, with.fallback_task = p.fallback_task;
    with.fallback_topology = p.fallback_topology, with.answers = p.answers, with.push = p.push, with.push_stages = p.push_stages;
    std::copy(std::begin(p.codes), std::end(p.codes), std::begin(with.codes));
    if (!(with.layout = *layout = snow_layout(p))) return VK_NULL_HANDLE;
    const VkShaderModule module = make_module(code, p.key, nullptr);
    if (!module) return VK_NULL_HANDLE;
    with.stages[fragment].module = module;
    const VkPipeline pl = build_graphics(with, s, at, topo);
    vkDestroyShaderModule(dev.device, module, nullptr);
    with.layout = VK_NULL_HANDLE;
    return pl;
}

/// The entry's pipeline with the snow in it, for a draw that takes it; null: none yet, or none ever, and the draw goes with its own
SnowPipe* snow_pipe(PipeEntry& e, const Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology topo) {
    if (!snow_takes(s, at)) return nullptr;
    if (SnowPipe* const k = e.snow.get()) return k->state.load(std::memory_order_acquire) == SnowPipe::kReady ? k : nullptr;
    if (!e.ready.load(std::memory_order_acquire) || !p.set_layout) return nullptr;
    {
        std::lock_guard lk(snow_mu);
        if (snow_none.count(snow_key(p))) {
            e.snow.reset(new SnowPipe);
            e.snow->state.store(SnowPipe::kNone, std::memory_order_relaxed);
            return nullptr;
        }
    }
    if (snow_open.load(std::memory_order_relaxed) >= kSnowAtOnce) return snow_asked.fetch_add(1, std::memory_order_relaxed), nullptr;   // (asked again at a later draw)
    snow_open.fetch_add(1, std::memory_order_relaxed);
    e.snow.reset(new SnowPipe);
    struct Job {
        SnowPipe* k;   // (its entry is not let go while it is being made: pipeline_sweep)
        const Program* p;
        NvnState s;
        Targets at;
        VkPrimitiveTopology topo;
    };
    auto job = std::make_shared<Job>(Job{e.snow.get(), &p, s, at, topo});
    const auto over = [job](VkPipeline pl, VkPipelineLayout layout, bool none) {
        if (pl) job->k->pipeline = pl, job->k->layout = layout, snow_made.fetch_add(1, std::memory_order_relaxed);
        if (!pl && !none) snow_lost.fetch_add(1, std::memory_order_relaxed);
        if (none) {
            std::lock_guard lk(snow_mu);
            snow_none.insert(snow_key(*job->p));
        }
        job->k->state.store(pl ? SnowPipe::kReady : SnowPipe::kNone, std::memory_order_release);
        snow_open.fetch_sub(1, std::memory_order_relaxed);
    };
    jobs_push([job, over] {
        VkPipelineLayout layout = VK_NULL_HANDLE;
        bool none = false;
        const auto t0 = std::chrono::steady_clock::now();
        const VkPipeline pl = snow_build(*job->p, job->s, job->at, job->topo, &layout, &none);
        const int64_t took = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count();
        snow_ns.fetch_add(took, std::memory_order_relaxed), snow_built.fetch_add(1, std::memory_order_relaxed);
        if (took > snow_longest.load(std::memory_order_relaxed)) snow_longest.store(took, std::memory_order_relaxed);   // (one builds at a time)
        over(pl, layout, none);
    }, false, nullptr, [over]() noexcept { over(VK_NULL_HANDLE, VK_NULL_HANDLE, false); });
    return nullptr;
}

/// The scene's camera of a draw: the vertex stage's, or the mesh stage's
const nvn_p_bind_buf& snow_camera(const NvnState& s, const Program& p) { return (p.mesh || p.fallback) && s.ubo[7][0].addr ? s.ubo[7][0] : s.ubo[0][0]; }

/// A draw's pipeline with the snow, in pl, and its camera's block; null: there is none, and pl stays
inline SnowPipe* snow_of_draw(VkCommandBuffer cmd, PipeEntry& e, const Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology topo, int& slot, VkPipeline& pl) {
    if (!snow::wanted()) [[likely]] return nullptr;
    SnowPipe* const k = snow_pipe(e, p, s, at, topo);
    if (!k) return nullptr;
    const nvn_p_bind_buf& camera = snow_camera(s, p);
    slot = snow::slot_make(cmd, camera.addr, camera.size, at.width, at.height);
    if (slot < 0) return nullptr;
    pl = k->pipeline;
    return k;
}

/// The snow's set for the pipeline just bound, after the draw's own
void snow_bind(VkCommandBuffer cmd, SnowPipe& k, int slot) {
    const uint64_t now = texture_frame_no();
    if (!k.since) k.since = now;
    const VkDescriptorSet set = snow::set_of(slot, (int)std::min<uint64_t>((now - k.since) / kSnowFrames, snow::kSteps - 1));
    CmdBound& cb = bound();
    cb.snow_slot = slot, snow_binds++;
    if (cb.snow_set == set && cb.snow_layout == k.layout) return;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, k.layout, 1, 1, &set, 0, nullptr);
    cb.snow_set = set, cb.snow_layout = k.layout;
}
}   // namespace
namespace snow {
void pipelines_let_go() {
    const uint64_t after = vk_retirement_value();
    if (!after || !pr_keep()) return;   // (nothing says when they are done with: they go with their entries)
    std::lock_guard nl(note_mu);
    std::vector<PrDead> out;
    for (auto& [key, e] : pipelines) {
        if (!e->snow || snow_making(e.get())) continue;
        if (e->snow->pipeline) out.push_back({e->snow->pipeline, after});
        e->snow.reset();
    }
    std::lock_guard lk(pr_dead_mu);
    pr_dead.insert(pr_dead.end(), out.begin(), out.end());
}
std::string pipelines_said(double frames) {
    std::string why;
    std::lock_guard lk(snow_mu);
    for (const auto& [text, n] : snow_why) why += (why.empty() ? "" : ", ") + std::to_string(n) + " " + text;
    char line[700];
    const uint32_t built = snow_built.exchange(0, std::memory_order_relaxed);
    const double ms = snow_ns.exchange(0, std::memory_order_relaxed) / 1e6, longest = snow_longest.exchange(0, std::memory_order_relaxed) / 1e6;
    snprintf(line, sizeof line, "%u pipelines have it (%u since the last line, %.1f ms each, the longest %.0f), %u could not be made; %zu programs take none (%s); %.0f draws a frame waited for a worker, %.0f changes to a pipeline with it a frame",
             snow_made.load(std::memory_order_relaxed), built, built ? ms / built : 0.0, longest, snow_lost.load(std::memory_order_relaxed), snow_none.size(), why.c_str(), snow_asked.exchange(0, std::memory_order_relaxed) / frames,
             snow_binds / frames);
    snow_binds = 0;
    return line;
}
}   // namespace snow
