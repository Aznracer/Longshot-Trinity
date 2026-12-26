// (Longshot Trinity v0.8.96, after Longshot Oberon 4.5.0's TURBO8 and TURBO9, RUN1 to RUN4, by rimidalv333) RX_VK_DRAW_RUNS: draws in a row the short way.
// Included once, in vk_draw.cpp before draw() (after prog_memo.h, whose texture answers it asks).
//
// The shadow cascades, the depth prepass and the scene draw a thousand things and more in a row with one program and one state: only the object's uniform
// block, its vertices and its indices change, and now and then a texture. Each went the whole way of draw(): the program and the pipeline looked up, every
// switch asked, every piece of state compared, ~3.6 us each on a PS5 Pro, and with 3,000 of them a frame the render thread is what holds the frame up: at
// 1080p the GPU has 3.6 ms less to do than at 1440p, and Hyrule Field gains 4 fps. Here a draw after one like it binds its buffers and draws, nothing else,
// while all that the whole way would look at is as it was for the draw before:
//   - a plain draw of the same program, targets, pass, command buffer and primitive, every byte of the state but the bound buffers the same, nothing
//     registered or destroyed since;
//   - a program with buffers it only reads and textures one by one: no images, texel buffers or tables, nothing written;
//   - what is bound on the command buffer is what that draw left there (CmdBound, Pushed: the trackers the whole way goes by);
//   - before the frame's tail (console_order.h): there each bind may be a copy, and each draw goes the whole way.
// A texture may be another when the texture memo knows it, neither it nor the one before is drawn to or a depth texture (those have layouts, and passes that end
// for them), and both answer the program's translation the same. The way a mesh is culled, its depth bias, strides, viewport or stencil words may be others too:
// the pipeline is looked up and the dynamic state set by the same functions the whole way calls.
//
// It proves itself as it runs: the first draws of a session, the first of each program and one in 64 (in 256 once 20,000 of its kind were equal, in 1,024 after
// 200,000) go the whole way, with what the short way would have bound worked out before, and the two are compared (RunCheck). The third difference turns the
// short way off for that kind of draw for the session; each has a line that says what differed.
// RX_VK_DRAW_RUNS=0: off; 1: draws with a depth target alone; 2: with colour targets too; 3 (the default): and of programs that follow pointers.
// HOS_AB=RX_VK_DRAW_RUNS=0 measures it within one run
namespace {
enum RunKind : uint8_t { kRunDepth, kRunColour, kRunFollow, kRunKinds };
enum RunWhy : uint8_t { kRunProgram, kRunPass, kRunCall, kRunState, kRunSlots, kRunTexture, kRunBuffer, kRunTail, kRunSeldom, kRunImages, kRunWrites, kRunTables, kRunOther, kRunWhys };
const char* const kRunWhy[kRunWhys] = {"another program", "another pass", "another call", "another state", "textures registered or gone", "a texture not known yet, or drawn to",
                                       "a buffer not bound", "in the frame's tail", "its runs are short", "images", "buffers written", "tables", "other"};

/// One descriptor of a run's program, 24 bytes of what is pushed: what it is, the same at each draw, and what it was made from last
struct RunBuf {
    enum : uint8_t { kUniform, kStorage, kTexture };
    const Stage* st;
    const Shader::TextureDescriptor* tex;
    uint32_t offset;      // (a storage buffer's words in its bank; a uniform buffer's: how far its program's buffers' addresses lie in it, 0 unless it follows pointers)
    uint8_t kind, ns, index;
    bool c2;              // (a texture whose handle is a word of the driver's bank: it moves only with the stage's tex_gen)
    bool nothing;         // (its word is a buffer's address: no texture is bound for it, whatever it says)
    bool picked;          // (a storage buffer whose address may be bare: Info::native_global_bounds)
    // as it was bound last
    bool movable;         // (another texture may take its place)
    bool placed, noted;   // (a buffer: what it was made from is kept; it is read where it lies, and says so for each draw: memory_co_in_place)
    uint32_t handle;
    uint64_t addr, size, from, from_size;
};
/// What a program's runs need to know of it, worked out once
struct RunShape {
    static constexpr uint32_t kMost = 60;
    uint64_t key = 0, variant = 0;
    int never = -1;       // (a RunWhy: it has something no run can bind)
    uint32_t n = 0;
    uint64_t textures = 0, buffers = 0;   // (which of them are, one bit each; and which buffers are to be looked at for each draw)
    bool from_memory = false;             // (a texture's handle is read from memory: asked for each draw)
    bool follows = false;                 // (it reads the game's memory by pointers)
    uint32_t begun = 0, drawn = 0, checks = 0;
    RunBuf buf[kMost];
};
TLS_OBJECT(run_shapes, FlatMap<uintptr_t, RunShape*>)
TLS_OBJECT(run_shapes_store, std::deque<RunShape>)   // (they stay where they are)

struct DrawRun {
    // (the state but the bound buffers: blending, depth, polygons, vertex inputs and strides; viewport, scissor, stencil, bias and what is enabled)
    static constexpr size_t kAt1 = offsetof(NvnState, blend), kTo1 = offsetof(NvnState, vbuf);
    static constexpr size_t kAt2 = offsetof(NvnState, viewport), kTo2 = offsetof(NvnState, copy_stride);
    bool on = false;
    bool complete = false, colour = false, ask = false;   // (every vertex stream bound; with colour targets; a texture's handle is asked for at each draw)
    RunKind kind = kRunDepth;
    int prim = 0;
    VkPrimitiveTopology topo{};
    uint32_t n = 0;
    uint64_t textures = 0, buffers = 0;
    Program* p = nullptr;
    RunShape* shape = nullptr;
    PipeEntry* entry = nullptr;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkDescriptorUpdateTemplate tpl = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    int64_t pass = -1;
    uint64_t rt_serial = 0, prog_gen = 0;
    uint64_t stamp = 0, updates = 0, view = 0, writes = 0;   // (what the buffers' places stand by)
    uint64_t vb_stamp = 0;
    uint64_t registered = 0, destroyed = 0, samplers = 0;    // (and the textures')
    uint32_t epoch = 0;
    uint64_t tex_gen[kNvnStages]{};
    nvn_prog prog{};
    NVNbufferRange vbuf[16]{};
    uint8_t state1[kTo1 - kAt1], state2[kTo2 - kAt2];
    RunBuf buf[RunShape::kMost];
    // (the last draw that went the whole way: its program and pass, for the second in a row; its pipeline, for RunCheck)
    const Program* last = nullptr;
    const PipeEntry* whole_entry = nullptr;
    int64_t last_pass = -1;
    uint64_t whole_n = 0;   // (how many have, so far)
};
TLS_OBJECT(draw_run, DrawRun)

struct {
    int64_t drawn[kRunKinds] = {}, checked[kRunKinds] = {}, moved = 0, restated = 0, whole = 0, why[kRunWhys] = {};   // (since the last log)
    int64_t all_checked[kRunKinds] = {}, all_equal[kRunKinds] = {}, differ[kRunKinds] = {};
    uint32_t turn = 0, tries = 0, one_in[kRunKinds] = {63, 63, 63};
    bool broken[kRunKinds] = {};
} run_st;
int g_draw_runs = 0;   // (this recording's RX_VK_DRAW_RUNS: draw_runs_begin_recording)

inline bool run_no(RunWhy w) { return run_st.why[w]++, false; }
inline bool runs_on(int kind) { return g_draw_runs > kind && !run_st.broken[kind]; }

/// A recording begins (after the switches it goes by were read for it)
void draw_runs_begin_recording() {
    static const int env = [] {
        const char* e = getenv("RX_VK_DRAW_RUNS");
        int mode = !e || !*e ? 3 : env_value_off(e) ? 0 : std::clamp(atoi(e), 1, 3);
        const char* why = nullptr;
        // (what looks at each draw, or changes how one is made: such a run draws every one the whole way)
        for (const char* name : {"RX_VK_BARRIER_EVERY_DRAW", "RX_VK_SKIP_FILE", "RX_VK_DUMP_EACH", "RX_VK_LOG_RESTART", "RX_VK_PROBE", "RX_VK_PASS_TRACE", "RX_VK_EXPOSURE_LOG", "RX_VK_PUSH_ALL",
                                 "RX_VK_PROF_FINE", "RX_VK_LOG_DRAWS", "RX_VK_DRAW_STATS", "RX_VK_DLSS_TRACE", "RX_VK_TRACE_TEX", "RX_VK_WATCH_PROG", "RX_VK_NO_MESH",
                                 "RX_VK_LOG_WRITTEN", "RX_VK_PEEK_PROG", "RX_VK_SSBO_STRETCH", "RX_VK_SSBO_WIDE", "RX_VK_GP_TABLE", "RX_VK_SLOW_DESC", "RX_VK_REACTIVE", "RX_VK_DLSS", "RX_VK_FSR4",
                                 "RX_VK_XESS"})
            if (const char* v = getenv(name); v && *v && !env_value_off(v)) why = name;
        if (ub_snapshot_wanted()) why = "RX_VK_UB_SNAPSHOT";   // (its copies are read when a build is over: UbReadsScope)
        if (desc_reuse_level() == 0) why = "RX_VK_DESC_REUSE=never";
        if (prog_memo_mode() != 1) why = "RX_VK_PROG_MEMO";
        if (stats_dir()) why = "RX_VK_DRAW_STATS";
        if (mode && why) mode = 0, logf("vk: draws in a row go the whole way each: %s is set", why);
        else if (mode)
            logf("vk: draws in a row go a short way (%s), checked against the whole one as they come (RX_VK_DRAW_RUNS=0: off)",
                 mode == 1 ? "with a depth target alone" : mode == 2 ? "with colour targets too" : "with colour targets and of programs that follow pointers too");
        return mode;
    }();
    draw_run().on = false;
    const int v = env && host && host->ab_value ? std::clamp(host->ab_value("RX_VK_DRAW_RUNS", env), 0, 3) : env;
    const bool able = push_packed_on() && draw_overhead_lean_mode == 1 && tex_desc_memo_mode == 1 && ubo_ssbo_fast_mode == 1 && !checkpoints_on() && !gprof_on() && !reactive::wanted();
    g_draw_runs = able ? v : 0;
}

/// What a texture's handle answers the program's translation (prog_memo.h)
inline uint8_t run_answer(SlotAnswers& t, uint32_t handle) {
    const uint32_t id = handle & 0xFFFFF;
    const uint8_t a = id < SlotAnswers::kFast ? t.fast[id] : SlotAnswers::kUnknown;
    return a != SlotAnswers::kUnknown ? a : slot_answer_slow(t, handle);
}

[[gnu::noinline, gnu::cold]] RunShape* run_shape_make(const Program& p) {
    auto& store = run_shapes_store();
    store.emplace_back();
    RunShape& sh = store.back();
    sh.key = p.key, sh.variant = p.variant;
    const auto never = [&](RunWhy w) { return sh.never = w, &sh; };
    if (!p.push || p.fallback || p.fallback_task || p.compute || p.key == 0x3427a1dbefd5e02cull) return never(kRunOther);   // (the last: draw()'s MaskGuard)
    if (writes_memory(p)) return never(kRunWrites);
    for (const Stage& st : p.stages) {
        const Shader::Info& in = st.info;
        if (!in.image_descriptors.empty() || !in.texture_buffer_descriptors.empty() || !in.image_buffer_descriptors.empty()) return never(kRunImages);
        if ((unsigned)st.nvn_stage > 4) return never(kRunOther);
        sh.follows |= in.uses_global_memory;
        const auto add = [&](uint8_t kind) -> RunBuf* {
            if (sh.n == RunShape::kMost) return nullptr;
            RunBuf& b = sh.buf[sh.n++] = {};
            b.st = &st, b.kind = kind, b.ns = (uint8_t)st.nvn_stage;
            return &b;
        };
        for (const auto& c : in.constant_buffer_descriptors)   // (the order build_descriptors has them in)
            for (uint32_t k = 0; k < c.count; k++) {
                RunBuf* b = add(RunBuf::kUniform);
                if (!b || c.index + k >= 3 + 16) return never(kRunOther);
                b->index = (uint8_t)(c.index + k);
                if (b->index != 1) sh.buffers |= 1ull << (sh.n - 1);   // (c1 is the program's own words: one copy a recording)
                if (in.uses_global_memory)
                    for (const auto& d : in.storage_buffers_descriptors)
                        if (d.cbuf_index == b->index) b->offset = std::max(b->offset, Shader::SimTurfStorageOrig(d) + d.count * 16u);
            }
        for (const auto& d : in.storage_buffers_descriptors) {
            if (d.count != 1 || d.is_written || Shader::IsSimTurfStorage(d) || (d.cbuf_index == 0 && (d.cbuf_offset == 0xff0 || d.cbuf_offset >= 0x880))) return never(kRunTables);
            if (d.cbuf_index == 1 || d.cbuf_index == 2 || d.cbuf_index >= 3 + 16) return never(kRunOther);
            RunBuf* b = add(RunBuf::kStorage);
            if (!b) return never(kRunOther);
            b->index = (uint8_t)d.cbuf_index, b->offset = d.cbuf_offset, b->picked = in.native_global_bounds && d.cbuf_index != 0;
            sh.buffers |= 1ull << (sh.n - 1);
        }
        const bool fragment = st.vk_stage == VK_SHADER_STAGE_FRAGMENT_BIT;
        for (const auto& t : in.texture_descriptors) {
            if (t.count != 1) return never(kRunTables);
            RunBuf* b = add(RunBuf::kTexture);
            if (!b) return never(kRunOther);
            b->tex = &t, b->c2 = tex_desc_memo::c2_can_read(st.nvn_stage, t);
            b->nothing = fragment && handle_is_storage_pointer(in, t, 0);
            sh.from_memory |= !b->c2;
            sh.textures |= 1ull << (sh.n - 1);
        }
    }
    if (!sh.n) return never(kRunOther);
    return &sh;
}
inline RunShape* run_shape(const Program& p) {
    if (auto* f = run_shapes().find((uintptr_t)&p); f && f->second->key == p.key && f->second->variant == p.variant) [[likely]] return f->second;
    return run_shapes()[(uintptr_t)&p] = run_shape_make(p);
}

/// The handle a run's texture reads now
inline uint32_t run_handle(const NvnState& s, const RunBuf& b) {
    return b.c2 ? tex_desc_memo::c2_handle_of(s, b.ns, *b.tex, 0) : handle_of(s, *b.st, *b.tex, 0);
}
/// The run's next draw's textures, over the ones pushed for the draw before it. 0: the same ones, 1: some changed, -1: one that only the whole way can bind
/// (packed may have been written to)
int run_textures(const NvnState& s, DrawRun& r, uint8_t* packed) {
    SlotAnswers& known = slot_answers();
    if (known.reg != r.registered) known.reg = r.registered, std::memset(known.fast, SlotAnswers::kUnknown, sizeof known.fast);
    tex_desc_memo::State& memo = tex_desc_memo_tls();
    uint64_t destroyed = r.destroyed;
    int changed = 0;
    for (uint64_t left = r.textures; left; left &= left - 1) {
        const uint32_t i = (uint32_t)__builtin_ctzll(left);
        RunBuf& b = r.buf[i];
        if (b.c2 && s.tex_gen[b.ns] == r.tex_gen[b.ns]) continue;   // (the game's own bindings of that stage are the last draw's)
        const uint32_t h = run_handle(s, b);
        if (h == b.handle) continue;
        if (b.nothing) {   // (nothing is bound for it, but the program's variant was picked by what it says)
            if (!h || !b.handle || run_answer(known, h) != run_answer(known, b.handle)) return -1;
            b.handle = h;
            continue;
        }
        if (!h || !b.movable || run_answer(known, h) != run_answer(known, b.handle)) return -1;
        const VkImageViewType vt = view_type(b.tex->type);
        tex_desc_memo::HitResult hr;
        const auto touch = [&](tex_desc_memo::State& st, tex_desc_memo::Entry& e, uint32_t epoch, bool defer) { tex_desc_touch_slow(st, e, epoch, defer, &destroyed); };
        if (!tex_desc_memo::lookup(memo, h, vt, b.tex->is_depth, true, r.epoch, destroyed, tex_desc_exact_stale, dummies.view[(int)vt], hr, texture_still_resolved, tex_desc_zero_sampler,
                                   touch, texture_slot_version) ||
            hr.sampled_tex || hr.depth_tex || hr.fp_dummy || hr.nonzero_dummy || draw_overhead_lean::image_unbindable(hr.img, dev.null_descriptor))
            return -1;
        static_assert(offsetof(VkDescriptorImageInfo, imageLayout) == 16);
        std::memcpy(packed + i * 24, &hr.img, 20);
        b.handle = h, changed = 1;
    }
    if (changed && (registrations_generation() != r.registered || texture_destroy_generation() != r.destroyed || sampler_registrations_generation() != r.samplers))
        return -1;   // (a texture brought up to date took another one's place)
    std::memcpy(r.tex_gen, s.tex_gen, sizeof r.tex_gen);
    return changed;
}
/// Its buffers the same way
int run_buffers(const NvnState& s, DrawRun& r, uint8_t* packed) {
    const uint64_t stamp = lean_bind_stamp(), updates = ub_generation(), view = memory_capture_view(), writes = g_co_writes;
    const bool stands = stamp == r.stamp && updates == r.updates && view == r.view && writes == r.writes;
    const uint64_t salign = storage_binding_align();
    int changed = 0;
    for (uint64_t left = r.buffers; left; left &= left - 1) {
        const uint32_t i = (uint32_t)__builtin_ctzll(left);
        RunBuf& b = r.buf[i];
        VkDescriptorBufferInfo now;
        if (b.kind == RunBuf::kStorage) {   // (as build_descriptors has a plain one, only read)
            const uint64_t from = b.index ? s.ubo[b.ns][b.index - 3].addr : s.ssbo_gen[b.ns], from_size = b.index ? s.ubo[b.ns][b.index - 3].size : 0;
            if (stands && b.placed && from == b.from && from_size == b.from_size) {
                if (b.noted) memory_co_in_place(kCoRead, b.addr);
                continue;
            }
            const uint64_t noted = memory_co_in_place_n();
            const uint64_t addr = stage_cbuf_word(s, *b.st, b.index, b.offset) | (uint64_t)stage_cbuf_word(s, *b.st, b.index, b.offset + 4) << 32;
            uint64_t size = stage_cbuf_word(s, *b.st, b.index, b.offset + 8);
            b.from = from, b.from_size = from_size, b.placed = true, b.addr = addr;
            if (!addr) {
                now = dev.null_descriptor ? VkDescriptorBufferInfo{VK_NULL_HANDLE, 0, VK_WHOLE_SIZE} : VkDescriptorBufferInfo{zero_buffer, 0, 16};
            } else {
                bool bare = false;
                if (b.picked && !(addr & 3) && host->gpu_guest(addr)) {
                    const uint64_t end = gpu_pool_end(addr);
                    const bool sized = size && !stage_cbuf_word(s, *b.st, b.index, b.offset + 12) && end > addr && size <= end - addr;
                    if (!sized && end > addr) size = std::min<uint64_t>(end - addr, 8ull << 20) & ~3ull, bare = true;
                }
                const uint64_t base = addr & ~(salign - 1), n = std::max<uint64_t>(((size + (addr - base)) + 3) & ~3ull, 16);
                if (base >= (1ull << 40)) return -1;   // (a virtual pool's: gp_table_cover)
                BufferRef q{};
                if (bare) {
                    q = gpu_buffer_bind(base, n, false);
                    if (q) memory_co_in_place(kCoBare, r.p->key);
                } else {
                    q = fast_read_bind(base, n);
                }
                if (!q) return -1;
                now = {q.buffer, q.offset, n};
            }
            b.noted = memory_co_in_place_n() != noted;
        } else {
            if (b.index >= 3) {
                const nvn_p_bind_buf& u = s.ubo[b.ns][b.index - 3];
                if (stands && b.placed && u.addr == b.addr && u.size == b.size) {
                    if (b.noted) memory_co_in_place(kCoRead, b.addr);
                    continue;
                }
                b.addr = u.addr, b.size = u.size, b.placed = true;
            }
            const uint64_t noted = memory_co_in_place_n();
            if (!uniform_quick(s, *b.st, b.index, &now, b.offset)) now = uniform_range(s, *b.st, b.index);
            b.noted = memory_co_in_place_n() != noted;
        }
        if (std::memcmp(packed + i * 24, &now, 24)) std::memcpy(packed + i * 24, &now, 24), changed = 1;
    }
    r.stamp = lean_bind_stamp() == stamp ? stamp : ~0ull, r.updates = updates, r.view = view, r.writes = writes;
    return changed;
}
/// Its vertex streams, over the ones bound (vb): the streams that changed, [lo, hi). As draw() binds them
void run_vertices(const NvnState& s, DrawRun& r, LastVb& vb, uint32_t& lo, uint32_t& hi) {
    const uint64_t stamp = lean_bind_stamp();
    lo = 16, hi = 0;
    const bool stands = stamp == r.vb_stamp && r.complete;
    if (stands && !std::memcmp(r.vbuf, s.vbuf, sizeof r.vbuf)) return;
    bool complete = true;
    for (uint32_t b = 0; b < 16; b++) {
        const NVNbufferRange& v = s.vbuf[b];
        if (stands && v.address == r.vbuf[b].address && v.size == r.vbuf[b].size) continue;
        VkBuffer buffer = zero_buffer;
        VkDeviceSize o = 0, z = 65536, stride = 0;
        if (b != 15 && v.address) {
            const uint64_t size = std::max<uint64_t>(v.size, 1), now = lean_bind_stamp();
            BufferRef q;
            if (vertex_bind_reuse(v.address, size, now, kept_vb[b].addr, kept_vb[b].size, kept_vb[b].stamp, kept_vb[b].ok)) {
                q = kept_vb[b].ref;
            } else {
                q = v.size ? geometry_bind(v.address, size) : geometry_bind_at(v.address, size);
                kept_vb[b] = {v.address, size, lean_bind_stamp(), q, q ? 1 : 0};
            }
            if (q) buffer = q.buffer, o = q.offset, z = v.size ? v.size : VK_WHOLE_SIZE, stride = s.vstream[b].stride;
            else complete = false;
        }
        if (vb.b[b] == buffer && vb.o[b] == o && vb.z[b] == z && vb.s[b] == stride) continue;
        vb.b[b] = buffer, vb.o[b] = o, vb.z[b] = z, vb.s[b] = stride;
        lo = std::min(lo, b), hi = b + 1;
    }
    std::memcpy(r.vbuf, s.vbuf, sizeof r.vbuf);
    r.complete = complete, r.vb_stamp = lean_bind_stamp() == stamp ? stamp : ~0ull;
}

/// What the short way would have bound for a draw that goes the whole way; compared when that is done
struct RunCheck {
    bool armed = false;
    bool moved, indexed, restated;   // (moved: textures of its own; restated: another state: its dynamic state is set by one function both ways)
    RunKind kind;
    uint32_t n;
    int draws;
    int64_t which_pass;
    uint64_t textures, whole_n;
    const Program* p;
    const PipeEntry* entry;
    BufferRef ib;
    uint64_t ib_bytes;
    VkIndexType itype;
    uint8_t packed[RunShape::kMost * 24], push[kPushSize];
    LastVb vb;
    DynState dyn;
    RunCheck() {}   // (nothing else: it is made for every draw)
    void compare() const;
    ~RunCheck() { if (armed) [[unlikely]] compare(); }
};
/// Two bound ranges the same: the same place, or two copies in the recording's stream with the same bytes (one is made anew each time it is asked for)
bool run_same_range(VkBuffer a, VkDeviceSize ao, VkDeviceSize az, VkBuffer b, VkDeviceSize bo, VkDeviceSize bz) {
    if (az != bz) return false;
    if (a == b && ao == bo) return true;
    if (a != b || !cur || a != cur->stream || az == VK_WHOLE_SIZE || ao + az > cur->used || bo + az > cur->used) return false;
    return !std::memcmp(static_cast<const uint8_t*>(cur->mapped) + ao, static_cast<const uint8_t*>(cur->mapped) + bo, az);
}
[[gnu::noinline, gnu::cold]] void RunCheck::compare() const {
    const char* what = nullptr;
    const DrawRun& r = draw_run();
    if (r.whole_n == whole_n) return;   // (it was left out: its pipeline was not ready, say)
    if (r.last != p) {   // (another variant of the program is ready since: that says nothing. Not so when its textures chose it)
        if (!moved) return;
        what = "its program";
    }
    const Pass& ps = pass();
    const CmdBound& cb = bound();
    const Pushed& pd = pushed()[0];
    uint32_t at = 0;
    if (what) {
    } else if (!ps.open || st_passes != which_pass || ps.draws != draws + 1) what = "its pass";
    else if (r.whole_entry != entry) what = "its pipeline";
    else if (!cb.dyn_valid || (!restated && std::memcmp(&cb.dyn, &dyn, sizeof dyn))) what = "its dynamic state";
    else if (p->uses_push && (!cb.push_valid || std::memcmp(cb.push_data, push, sizeof push))) what = "its push constants";
    else if (pd.packed_n != n * 24) what = "how many descriptors it has";
    else if (indexed && (cb.ib.type != (uint32_t)itype || (VkBuffer)(uintptr_t)cb.ib.buffer != ib.buffer)) what = "its indices";
    for (uint32_t i = 0; i < n && !what; i++) {
        if (textures >> i & 1) {   // (a sampler, a view, a layout, and four bytes of nothing)
            if (std::memcmp(packed + i * 24, pd.packed + i * 24, 20)) what = "a texture", at = i;
            continue;
        }
        VkDescriptorBufferInfo a, b;
        std::memcpy(&a, packed + i * 24, 24), std::memcpy(&b, pd.packed + i * 24, 24);
        if (!run_same_range(a.buffer, a.offset, a.range, b.buffer, b.offset, b.range)) what = "a buffer", at = i;
    }
    for (uint32_t i = 0; i < 16 && !what; i++)
        if (vb.s[i] != cb.vb.s[i] || !run_same_range(vb.b[i], vb.o[i], vb.z[i], cb.vb.b[i], cb.vb.o[i], cb.vb.z[i])) what = "a vertex stream", at = i;
    run_st.checked[kind]++, run_st.all_checked[kind]++;
    if (!what) {
        if (const int64_t k = ++run_st.all_equal[kind]; k == 20000) run_st.one_in[kind] = 255;
        else if (k == 200000) run_st.one_in[kind] = 1023;
        return;
    }
    run_st.broken[kind] = ++run_st.differ[kind] >= 3;
    logf("vk: draws in a row: after %lld equal ones, a draw of program %016llx%s%s would have differed the short way in %s (%u of %u)%s", (long long)run_st.all_equal[kind],
         (unsigned long long)p->key, moved ? " with textures of its own" : "", restated ? " in another state" : "", what, at, n,
         run_st.broken[kind] ? ": the third; every draw of its kind goes the whole way from here on" : "");
}

/// The pipeline of the run's next draw in another state; null: only the whole way will do
PipeEntry* run_restate(const NvnState& s, DrawRun& r) {
    // (what may be another: how polygons are drawn and the vertices' strides; viewport, scissor, depth range and bias, stencil words, blend colour)
    constexpr size_t kPoly = offsetof(NvnState, poly), kDepth = offsetof(NvnState, ds), kStreams = offsetof(NvnState, vstream), kRest = offsetof(NvnState, restart);
    static_assert(DrawRun::kAt1 < kPoly && kPoly < kDepth && kDepth < kStreams && kStreams < DrawRun::kTo1 && DrawRun::kAt2 < kRest && kRest < DrawRun::kTo2);
    const uint8_t* const now = reinterpret_cast<const uint8_t*>(&s);
    if (std::memcmp(now + DrawRun::kAt1, r.state1, kPoly - DrawRun::kAt1) || std::memcmp(now + kDepth, r.state1 + (kDepth - DrawRun::kAt1), kStreams - kDepth) ||
        std::memcmp(now + kRest, r.state2 + (kRest - DrawRun::kAt2), DrawRun::kTo2 - kRest))
        return nullptr;
    uint8_t types[8];
    color_types_of(cached_targets, types);
    PipeEntry* const pe = graphics_pipeline(*r.p, s, cached_targets, r.topo, types);
    if (!pe->ready.load(std::memory_order_acquire) || !pe->pipeline.load(std::memory_order_acquire)) return nullptr;
    r.vb_stamp = ~0ull;   // (the strides may be others: every stream looked at)
    return pe;
}

/// The run's next draw. True: drawn. False: the whole way, compared with what is in `check` when that is armed
bool draw_run_next(VkCommandBuffer cmd, const NvnState& s, const DrawArgs& d, DrawRun& r, RunCheck& check) {
    if (const uint64_t gen = state_prog_vattr_gen(s); !s.has_prog || ((!gen || gen != r.prog_gen) && std::memcmp(&s.prog, &r.prog, sizeof r.prog))) return run_no(kRunProgram);
    if (s.rt_serial != r.rt_serial || targets_serial != s.rt_serial || cmd != r.cmd || st_passes != r.pass) return run_no(kRunPass);
    if (d.mesh || d.indirect || d.prim != r.prim || d.count <= 0 || (d.indexed && d.itype == 0 && !dev.index_uint8) || !runs_on(r.kind) || dump_on()) return run_no(kRunCall);
    if (g_co_tail) return run_no(kRunTail);
    Pass& ps = pass();
    CmdBound& cb = bound();
    Pushed& pd = pushed()[0];
    Program& p = *r.p;
    if (!ps.open || cb.pipeline != r.pipeline || !cb.dyn_valid || !cb.vb_valid || pd.cmd != cmd || pd.layout != p.layout || pd.packed_n != r.n * 24 ||
        (p.uses_push && !(cb.push_valid && cb.push_layout == p.layout && cb.push_stages == p.push_stages)))
        return run_no(kRunPass);
    const uint8_t* const state = reinterpret_cast<const uint8_t*>(&s);
    PipeEntry* restate = nullptr;
    if ((std::memcmp(state + DrawRun::kAt1, r.state1, sizeof r.state1) || std::memcmp(state + DrawRun::kAt2, r.state2, sizeof r.state2)) && !(restate = run_restate(s, r)))
        return run_no(kRunState);
    if (r.textures && (registrations_generation() != r.registered || texture_destroy_generation() != r.destroyed || sampler_registrations_generation() != r.samplers ||
                       texture_epoch() != r.epoch))
        return run_no(kRunSlots);
    std::optional<SkinnedDraw> skinned;   // (a moving model's, for frame generation and the upscalers: as draw() has it)
    if (draw_overhead_lean::skin_check_needed(env_temporal_or_fg(), opts.dlss, opts.framegen, upscaler_rows::OFF)) [[unlikely]] {
        if (temporal_wanted()) return run_no(kRunCall);   // (NVIDIA's and FSR 4's passes come between draws)
        skin_check(s, p, d, cached_targets, skinned.emplace());
        if (draw_overhead_lean::hidden_depth_draw_needed(temporal_hidden_mesh_mode(), skinned->depth != nullptr, hidden_meshes_one != nullptr && hidden_meshes_one->t.active()))
            return run_no(kRunCall);
    }
    const VkIndexType itype = d.itype == 0 ? VK_INDEX_TYPE_UINT8_EXT : d.itype == 1 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;
    const uint32_t unit = d.itype == 0 ? 1 : d.itype == 1 ? 2 : 4;
    const uint64_t index_bytes = (uint64_t)d.count * unit;
    const bool ask = r.textures && (r.ask || std::memcmp(s.tex_gen, r.tex_gen, sizeof r.tex_gen));   // (its textures may be others)
    uint32_t lo, hi;
    ub_prog_key = p.key;   // (the Grass distance row: uniform_range)
    if (run_st.all_checked[r.kind] < 2000 || r.shape->checks < 16 || (++run_st.turn & run_st.one_in[r.kind]) == 0) [[unlikely]] {
        std::memcpy(check.packed, pd.packed, r.n * 24), check.vb = cb.vb;
        const int images = ask ? run_textures(s, r, check.packed) : 0;
        const int buffers = images < 0 ? -1 : run_buffers(s, r, check.packed);
        ub_prog_key = 0;
        if (buffers < 0) return run_no(images < 0 ? kRunTexture : kRunBuffer);
        run_vertices(s, r, check.vb, lo, hi);
        if (d.indexed && !(check.ib = geometry_bind(d.ibuf, index_bytes))) return false;
        check.n = r.n, check.textures = r.textures, check.draws = ps.draws, check.which_pass = r.pass, check.p = r.p, check.entry = restate ? restate : r.entry;
        check.kind = r.kind, check.restated = restate != nullptr, check.moved = images > 0, check.indexed = d.indexed, check.itype = itype, check.ib_bytes = index_bytes;
        check.dyn = cb.dyn;
        std::memcpy(check.push, cb.push_data, sizeof check.push);
        check.whole_n = r.whole_n, check.armed = true, r.shape->checks++;
        return false;
    }
    const int images = ask ? run_textures(s, r, pd.packed) : 0;
    const int buffers = images < 0 ? -1 : run_buffers(s, r, pd.packed);
    ub_prog_key = 0;
    cb.desc.valid = false;   // (the next draw that goes the whole way builds its own)
    if (buffers < 0 || !ps.open || st_passes != r.pass) {   // (what was pushed is not what is noted any more)
        pd.cmd = VK_NULL_HANDLE;
        return run_no(images < 0 ? kRunTexture : kRunBuffer);
    }
    BufferRef ib;
    if (d.indexed && !(ib = geometry_bind(d.ibuf, index_bytes))) return pd.cmd = VK_NULL_HANDLE, run_no(kRunBuffer);
    // (from here on it is drawn)
    if (buffers | images) push_packed_send(cmd, r.tpl, pd), pd.n = SIZE_MAX;
    if (restate) {
        const VkPipeline pl = restate->pipeline.load(std::memory_order_acquire);
        if (pr_keep()) {   // (grapnel, PR1: the area it was last drawn in)
            const uint32_t a = pr_area.load(std::memory_order_relaxed);
            if (restate->area.load(std::memory_order_relaxed) != a) restate->area.store(a, std::memory_order_relaxed);
        }
        if (pl != cb.pipeline) vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl), cb.pipeline = pl;
        dynamic_state_of_draw(cmd, s, cached_targets, r.topo, false, p);
        std::memcpy(r.state1, state + DrawRun::kAt1, sizeof r.state1), std::memcpy(r.state2, state + DrawRun::kAt2, sizeof r.state2);
        r.entry = restate, r.pipeline = pl;
        run_st.restated++;
    }
    run_vertices(s, r, cb.vb, lo, hi);
    if (lo < hi) {
        vkCmdBindVertexBuffers2(cmd, lo, hi - lo, cb.vb.b + lo, cb.vb.o + lo, cb.vb.z + lo, cb.vb.s + lo);
        cb.vertex_set.on = false;
    }
    frame_overlap_op(r.shape->follows && p.uses_push);   // (as push_constants says it)
    if (r.shape->follows && p.uses_push && g_co_on) memory_co_in_place(kCoPointers, p.key);
    draw_scene_notes(s, cached_targets);
    if (skinned && skinned->depth) [[unlikely]] temporal_note_skinned_draw(*skinned);
    OccGuard occ(cmd, d);
    if (!r.complete) occ.drop(kOccVertexInput);
    if (d.indexed) {
        const uint32_t first = bind_index_at(cmd, ib, unit, itype);
        occ.issue();
        COND_DRAW(vkCmdDrawIndexed(cmd, (uint32_t)d.count, (uint32_t)std::max(1, d.instances), first, d.base_vertex, (uint32_t)d.base_instance));
    } else {
        occ.issue();
        COND_DRAW(vkCmdDraw(cmd, (uint32_t)d.count, (uint32_t)std::max(1, d.instances), (uint32_t)d.first, (uint32_t)d.base_instance));
    }
    st_draws++, ps.draws++, run_st.drawn[r.kind]++, r.shape->drawn++, run_st.moved += images;
    return true;
}

/// A plain draw went the whole way: the ones after it may go the short way. From the second in a row of a program and a pass; from the first when that
/// program's runs have been long ones so far. at: its targets; samples: which of them it reads
void draw_run_begin(VkCommandBuffer cmd, const NvnState& s, const DrawArgs& d, Program& p, PipeEntry* entry, VkPipeline pipeline, VkPrimitiveTopology topo, const Targets& at, uint16_t samples,
                    bool complete) {
    DrawRun& r = draw_run();
    const bool again = r.last == &p && r.last_pass == st_passes;
    r.last = &p, r.last_pass = st_passes, r.whole_entry = entry, r.whole_n++;
    if (!g_draw_runs) return;
    run_st.whole++;
    RunShape& sh = *run_shape(p);
    if (sh.never >= 0) return void(run_no((RunWhy)sh.never));
    const bool colour = at.n != 0;
    const RunKind kind = sh.follows ? kRunFollow : colour ? kRunColour : kRunDepth;
    if (!runs_on(kind) || d.prim == NVN_DRAW_PRIMITIVE_QUADS || g_co_tail || dump_on()) return;
    if (sh.begun >= 4096) sh.begun /= 2, sh.drawn /= 2;
    if (!again && !(sh.begun >= 8 && sh.drawn >= sh.begun * 2)) return;
    if (sh.begun >= 64 && sh.drawn < sh.begun / 2 && (++run_st.tries & 15)) return void(run_no(kRunSeldom));
    // (its targets are the state's own, and neither it nor a draw of the pass before it read one of them: draw_hazards has nothing to say then)
    const Pass& ps = pass();
    if ((!at.n && !at.depth) || at.rt_serial != s.rt_serial || targets_serial != s.rt_serial || samples || ps.sampled_targets || !ps.open) return;
    if (at.depth && std::find(gfx_depth_sampled().begin(), gfx_depth_sampled().end(), at.depth) != gfx_depth_sampled().end()) return;
    const CmdBound& cb = bound();
    const Pushed& pd = pushed()[0];
    const DescTemplate* const dt = desc_template_for(p);
    if (!cb.vb_valid || !cb.dyn_valid || cb.pipeline != pipeline || pd.cmd != cmd || pd.layout != p.layout || !dt || !dt->push_tpl[0] || dt->data_bytes != sh.n * 24 || pd.packed_n != sh.n * 24)
        return;
    r.registered = registrations_generation(), r.destroyed = texture_destroy_generation(), r.samplers = sampler_registrations_generation(), r.epoch = texture_epoch();
    std::memcpy(r.buf, sh.buf, sh.n * sizeof r.buf[0]);
    for (uint64_t left = sh.textures; left; left &= left - 1) {
        const uint32_t i = (uint32_t)__builtin_ctzll(left);
        RunBuf& b = r.buf[i];
        b.handle = run_handle(s, b);
        if (b.nothing || !b.handle) continue;   // (no texture there: the same nothing for as long as there is none)
        VkDescriptorImageInfo t;
        std::memcpy(&t, pd.packed + i * 24, sizeof t);
        if (!t.imageView || std::find(std::begin(dummies.view), std::end(dummies.view), t.imageView) != std::end(dummies.view)) return void(run_no(kRunTexture));   // (a stand-in for one to come)
        const VkImageViewType vt = view_type(b.tex->type);
        const auto k = tex_desc_memo::peek(tex_desc_memo_tls(), b.handle, vt, b.tex->is_depth, true, r.destroyed, tex_desc_exact_stale, dummies.view[(int)vt], texture_still_resolved, texture_slot_version);
        if (!k.hit || k.img.imageView != t.imageView || k.img.sampler != t.sampler) return void(run_no(kRunTexture));   // (not what was bound a moment ago)
        b.movable = !k.depth_img && k.tex && !k.tex->gpu_written && t.imageLayout == VK_IMAGE_LAYOUT_GENERAL;
    }
    r.textures = sh.textures, r.buffers = sh.buffers, r.ask = sh.from_memory, r.colour = colour, r.kind = kind, r.n = sh.n;
    std::memcpy(r.tex_gen, s.tex_gen, sizeof r.tex_gen);
    r.prim = d.prim, r.topo = topo, r.p = &p, r.shape = &sh, r.entry = entry, r.pipeline = pipeline, r.tpl = dt->push_tpl[0], r.cmd = cmd;
    r.pass = st_passes, r.rt_serial = s.rt_serial, r.prog = s.prog, r.prog_gen = state_prog_vattr_gen(s);
    r.stamp = r.vb_stamp = ~0ull, r.complete = complete;
    const uint8_t* const state = reinterpret_cast<const uint8_t*>(&s);
    std::memcpy(r.state1, state + DrawRun::kAt1, sizeof r.state1), std::memcpy(r.state2, state + DrawRun::kAt2, sizeof r.state2);
    r.on = true, sh.begun++;
}
}   // namespace
void draw_runs_log(double frames) {
    if (frames <= 0 || !run_st.whole) return;
    static const char* const what[kRunKinds] = {"with a depth target alone", "with colour targets", "of programs that follow pointers"};
    int64_t all = 0;
    char line[700];
    int k = 0;
    line[0] = 0;
    for (int c = 0; c < kRunKinds; c++) {
        all += run_st.drawn[c];
        if (run_st.drawn[c] || run_st.checked[c] || run_st.broken[c])
            k += snprintf(line + k, sizeof line - (size_t)k, "%s %.0f %s (%.1f more compared, %lld equal of %lld so far%s)", k ? "," : "", run_st.drawn[c] / frames, what[c], run_st.checked[c] / frames,
                          (long long)run_st.all_equal[c], (long long)run_st.all_checked[c], run_st.broken[c] ? ": OFF" : "");
        run_st.drawn[c] = run_st.checked[c] = 0;
    }
    logf("vk: draws in a row (RX_VK_DRAW_RUNS): %.0f draws a frame the short way, %.0f plain ones the whole way:%s; %.0f with other textures, %.0f in another state", all / frames, run_st.whole / frames,
         k ? line : " none", run_st.moved / frames, run_st.restated / frames);
    k = 0, line[0] = 0;
    for (int w = 0; w < kRunWhys && k < (int)sizeof line - 80; w++)
        if (run_st.why[w]) k += snprintf(line + k, sizeof line - (size_t)k, "%s %s %.0f", k ? "," : "", kRunWhy[w], run_st.why[w] / frames);
    logf("vk: draws in a row, why one did not go on or none began, a frame:%s", k ? line : " nothing");
    std::memset(run_st.why, 0, sizeof run_st.why);
    run_st.moved = run_st.restated = run_st.whole = 0;
}
