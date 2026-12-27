// (v1.4.0, ahead.h) What the helper says of a draw, and when the render thread takes it. Included once, in vk_draw.cpp before draw(), after prog_memo.h and graphics_pipeline().
//
// A program hangs on the game's program, its vertex inputs, the targets' formats and what kind of texture each of its handles names. The helper has the first three from the
// stream; the handles only where they are words of the stage's own bindings (prog_memo.h's tex_mask): a program with a handle in the game's memory is left to the render thread, which
// alone may read that. The programs themselves it never looks for: it has a table like prog_memo's of what the render thread told it. The same for pipelines (pipe_fast.h).
namespace { namespace ah {
struct Letter {
    enum Kind : uint8_t { kProgram, kPipeline, kTargets } kind = kProgram;
    int tonemap = 0;   // (a program: found with the scene's programs these)
    union {
        ProgMemoEntry program;
        struct { uint64_t key; PipeEntry* pe; uint32_t pipes; } pipeline;
        struct { uint64_t hash, sign; uint8_t types[8]; VkFormat color[8], depth; int n; VkSampleCountFlagBits samples; } targets;
    };
    Letter() {}
};
ahead::Desk desk;
ahead::Letters<Letter, 256> letters;

/// What a pass's targets are bound by in the stream: the same words, the same targets
uint64_t targets_hash(const nvn_p_set_rt& rt) {
    uint64_t h = 0x9E3779B97F4A7C15ull;
    const auto add = [&](uint64_t v) { h = (h ^ v) * 0xBF58476D1CE4E5B9ull, h ^= h >> 31; };
    const auto view = [&](const nvn_view& v) {
        uint64_t w[2];
        std::memcpy(w, &v, sizeof w), add(w[0]), add(w[1]);
    };
    static_assert(sizeof(nvn_view) == 16);
    add((uint64_t)(uint32_t)rt.n);
    for (int i = 0; i < rt.n && i < 8; i++) {
        add((uint64_t)(uintptr_t)rt.color[i]), add(rt.has_cview[i]);
        if (rt.has_cview[i]) view(rt.cview[i]);
    }
    add((uint64_t)(uintptr_t)rt.depth), add(rt.has_dview);
    if (rt.has_dview) view(rt.dview);
    return h | 1;
}
/// What of them a program and a pipeline are made for
uint64_t targets_sign(int n, VkSampleCountFlagBits samples, const VkFormat color[8], VkFormat depth) {
    uint64_t h = (uint64_t)(uint32_t)n << 32 | (uint32_t)samples;
    for (int i = 0; i < 8 && i < n; i++) h = (h ^ (uint64_t)(uint32_t)color[i]) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
    return ((h ^ (uint64_t)(uint32_t)depth) * 0x94D049BB133111EBull) | 1;
}

// ---- the helper ----
struct Helper {
    struct Rt { uint64_t hash = 0, sign = 0; uint8_t types[8]{}; Targets at; };
    ProgMemo programs;
    Rt rts[256];
    const Rt* rt = nullptr;
    uint64_t rt_serial = ~0ull;
    uint64_t rt_key = 0, way = 0;   // (v1.4.4, draw_runs.h's places: the targets', and the one asked for last)
    uint32_t pipes = 0;
};
Helper* helper = nullptr;   // (made at its first job, and kept)
/// What it counted, for the log: added to by it, taken by the render thread (a count between the two may be lost)
struct { std::atomic<int64_t> draws, late, no_program, in_memory, no_targets, no_pipeline, busy_ns, jobs, sleeps; } told_by_helper;
inline void count(std::atomic<int64_t>& c, int64_t n = 1) { c.store(c.load(std::memory_order_relaxed) + n, std::memory_order_relaxed); }

/// A program the render thread found, into its table (program_for_fast's place for it)
void keep_program(ProgMemo& m, const ProgMemoEntry& e) {
    const uint64_t h = (e.serial ^ e.inputs ^ e.types * 0x9E3779B97F4A7C15ull ^ (uint64_t)e.kind << 2) * 0xBF58476D1CE4E5B9ull;
    const size_t set = (size_t)(h >> 32) & (ProgMemo::kSets - 1);
    size_t way = ProgMemo::kWays;
    for (size_t k = 0; k < ProgMemo::kWays && way == ProgMemo::kWays; k++)
        if (const ProgMemoEntry& o = m.e[set][k]; !o.p || (o.p == e.p && o.serial == e.serial && o.stages == e.stages && o.types == e.types && o.inputs == e.inputs && o.kind == e.kind)) way = k;
    if (way == ProgMemo::kWays) way = m.next[set]++ & (ProgMemo::kWays - 1);
    m.e[set][way] = e, m.e[set][way].reg = 0;   // (its textures are asked for at its first use: the generations kept with it are the render thread's)
}
/// A draw's program by its table. null: not in it; memory: it is, but the game's memory says which variant
const Program* find_program(ProgMemo& m, const NvnState& s, uint64_t types, uint64_t reg, bool& memory) {
    memory = false;
    const uint64_t serial = s.prog.serial;
    uint64_t stages = (uint64_t)s.prog.nstage << 32 | s.prog.magic;
    for (int i = 0; i < 6; i++) stages = stages * 1099511628211ull ^ s.prog.sd[i].data ^ (s.prog.sd[i].control << 1);
    uint64_t inputs = (uint64_t)(uint32_t)s.nvattr + 0x9E37;
    for (int i = 0; i < 16; i++) inputs = (inputs ^ s.vattr[i]) * 1099511628211ull;
    const uint64_t h = (serial ^ inputs ^ types * 0x9E3779B97F4A7C15ull ^ (uint64_t)(int)ProgramKind::Graphics << 2) * 0xBF58476D1CE4E5B9ull;
    const size_t set = (size_t)(h >> 32) & (ProgMemo::kSets - 1);
    for (size_t k = 0; k < ProgMemo::kWays; k++) {
        const size_t way = (m.recent[set] + k) & (ProgMemo::kWays - 1);
        ProgMemoEntry& e = m.e[set][way];
        if (!e.p || e.serial != serial || e.stages != stages || e.types != types || e.inputs != inputs || e.kind != (int)ProgramKind::Graphics || e.nvattr != s.nvattr ||
            std::memcmp(e.vattr, s.vattr, sizeof e.vattr) || !memo_usable(e.p))
            continue;
        if (e.answers && !e.answers->items.empty()) {
            if (e.answers->any || e.answers->buf_mask || e.answers->skip) return memory = true, nullptr;
            uint64_t src[2];
            memo_sources(s, *e.answers, src);
            if (!(e.reg == reg && src[0] == e.src[0] && src[1] == e.src[1])) {
                if (!memo_answers_hold(s, *e.p, *e.answers, reg)) continue;   // (another variant may be in the next way)
                e.reg = reg, e.src[0] = src[0], e.src[1] = src[1];
            }
        }
        m.recent[set] = (uint8_t)way;
        return e.p;
    }
    return nullptr;
}
void read_letters(Helper& H) {
    letters.read([&](const Letter& l) {
        if (l.kind == Letter::kProgram) {
            if (l.tonemap == H.programs.tonemap) keep_program(H.programs, l.program);   // (written before the others were chosen: none of theirs)
        } else if (l.kind == Letter::kPipeline) {
            if (l.pipeline.pipes == H.pipes) pipe_fast_tls().mine[l.pipeline.key] = l.pipeline.pe;
        } else {
            Helper::Rt& r = H.rts[l.targets.hash >> 20 & 255];
            r.hash = l.targets.hash, r.sign = l.targets.sign, r.at = Targets{};
            std::memcpy(r.types, l.targets.types, 8), std::memcpy(r.at.color_format, l.targets.color, sizeof r.at.color_format);
            r.at.depth_format = l.targets.depth, r.at.n = l.targets.n, r.at.samples = l.targets.samples;
            H.rt_serial = ~0ull;
        }
    });
}
} }   // namespace ah

/// (the helper) A job begins: its state is another's
void ahead_walk_begins() {
    if (!ah::helper) ah::helper = new ah::Helper;
    ah::Helper& H = *ah::helper;
    H.rt_serial = ~0ull;
    for (auto& set : H.programs.e)
        for (ProgMemoEntry& e : set) e.reg = 0;   // (the generations its textures were asked at are that state's own)
}
/// (the helper) Draw n of the job, at op
void ahead_prepare(const NvnState& s, int prim, uint32_t n, const uint8_t* op, uint32_t job) {
    ah::Helper& H = *ah::helper;
    auto& pf = pipe_fast_tls();
    // (first what a change after it would make wrong: a packet made across one is refused)
    const uint32_t pipes = pr_epoch.load(std::memory_order_acquire);
    const uint64_t reg = registrations_generation();
    const uint8_t tonemap = scene_tonemap_on();
    if (pipes != H.pipes) {   // (as graphics_pipeline: this thread's tables forget what was let go)
        H.pipes = pipes;
        for (auto& set : pf.l1)
            for (auto& w : set) w.valid = 0, w.pe = nullptr;
        pf.mine.clear();
    }
    if ((int)tonemap != H.programs.tonemap) {   // (as program_for_fast)
        H.programs.tonemap = tonemap;
        for (auto& set : H.programs.e)
            for (ProgMemoEntry& e : set) e.p = nullptr;
    }
    ah::read_letters(H);
    if (H.rt_serial != s.rt_serial) {
        const uint64_t hash = ah::targets_hash(s.rt);
        const ah::Helper::Rt& r = H.rts[hash >> 20 & 255];
        H.rt_serial = s.rt_serial, H.rt = r.hash == hash ? &r : nullptr, H.rt_key = run_targets_key(s.rt);
    }
    if (const uint64_t way = run_place_key(s.prog.serial, H.rt_key); way != H.way) H.way = way, run_place_ask(way, 2);   // (what the render thread kept of it: into the cache the two share)
    VkPrimitiveTopology topo;
    if (!H.rt || !topology(prim, topo)) return ah::count(ah::told_by_helper.no_targets);
    uint64_t types;
    std::memcpy(&types, H.rt->types, 8);
    bool memory;
    const Program* const p = ah::find_program(H.programs, s, types, reg, memory);
    if (memory) return ah::count(ah::told_by_helper.in_memory);
    PipeEntry* pe = nullptr;
    uint64_t key = 0;
    if (!p) {
        ah::count(ah::told_by_helper.no_program);
    } else if (!p->fallback) {
        const uint8_t eds = pipe_fast::make_eds_mask(dev.eds3_blend, dev.eds3_polygon, dev.eds3_clamp, dev.eds3_a2c);
        const int tc = topology_class(topo);
        pe = pipe_fast::lookup(pf, *p, s, H.rt->at, tc, eds);
        if (!pe) {
            uint16_t vl = 0;
            uint32_t fw = 0;
            key = pipe_fast::compute_pipeline_key(pf, *p, s, H.rt->at, tc, eds, &vl, &fw);
            if (const auto it = pf.mine.find(key); it != pf.mine.end()) pe = it->second, pipe_fast::store(pf, pe, *p, s, H.rt->at, tc, eds, vl, fw);
            else ah::count(ah::told_by_helper.no_pipeline);
        }
    }
    ahead::Packet& k = ah::desk.open(n);
    k.program = p, k.pipeline = pe, k.pipe_key = key, k.reg = reg, k.targets = H.rt->sign, k.pipes = pipes, k.tonemap = tonemap;
    ahead::Desk::put(k, op, job);
}

// ---- the render thread ----
const uint8_t* ahead_op = nullptr;   // (the plain draw in hand, vk_replay.cpp; null: none, or no helper)
uint32_t ahead_draw_n = 0;                // (its number in the job)
ahead::Desk& ahead_desk() { return ah::desk; }
namespace { namespace ah {
struct {
    int64_t taken_programs = 0, taken_pipelines = 0, asked = 0, missing = 0, refused = 0, unknown = 0, waited = 0, waited_most = 0;
} st;
ahead::Proof programs_proof, pipelines_proof;
const ahead::Packet* now = nullptr;   // (the packet of the draw in hand, once its program was looked at; null: none that holds)
const Program* now_program = nullptr;
uint64_t sign_now = 0, sign_serial = ~0ull;
const NvnState* sign_state = nullptr;

/// The targets of the draw in hand, told once each time they are bound
[[gnu::noinline]] void targets_are(const NvnState& s, const Targets& at, const uint8_t types[8], uint64_t sign) {
    sign_serial = s.rt_serial, sign_state = &s, sign_now = sign;
    static uint64_t sent[256][2] = {};
    const uint64_t hash = targets_hash(s.rt);
    uint64_t (&was)[2] = sent[hash >> 20 & 255];
    if (was[0] == hash && was[1] == sign_now) return;
    Letter l;
    l.kind = Letter::kTargets, l.targets.hash = hash, l.targets.sign = sign_now;
    std::memcpy(l.targets.types, types, 8), std::memcpy(l.targets.color, at.color_format, sizeof l.targets.color);
    l.targets.depth = at.depth_format, l.targets.n = at.n, l.targets.samples = at.samples;
    if (letters.send(l)) was[0] = hash, was[1] = sign_now;
}
[[gnu::noinline, gnu::cold]] void wrong(ahead::Proof& pr, const char* what, uint64_t a, uint64_t b, const Program* p) {
    const bool over = pr.said(false);
    logf("vk: draws prepared ahead: after %lld right ones, %s of program %016llx was not what the render thread found (%016llx, not %016llx)%s", (long long)pr.same, what,
         (unsigned long long)(p ? p->key : 0), (unsigned long long)a, (unsigned long long)b, over ? ": the third; it finds them itself from here on" : "");
}
/// Whether another variant answers for what is bound as well: with nothing bound at a handle, whatever a variant was made for there holds, and either is right
bool holds_too(const NvnState& s, const Program& its, const Program* p) {
    if (!p || its.key != p->key || !memo_usable(&its)) return false;
    if (its.answers.empty()) return true;
    const MemoAnswers* const m = memo_answers_of(its);
    return !m->skip && memo_answers_hold(s, its, *m, registrations_generation());
}
/// Its program without the helper's word, or beside it
[[gnu::noinline]] const Program* find_itself(const NvnState& s, ProgramKind kind, const uint8_t types[8], const ahead::Packet* k) {
    const Program* const p = program_for_fast(s, kind, types);
    if (!k) return p;
    if (k->program) {
        if (k->program == p || holds_too(s, *static_cast<const Program*>(k->program), p)) programs_proof.said(true);
        else wrong(programs_proof, "the program", static_cast<const Program*>(k->program)->variant, p ? p->variant : 0, p);
    } else if (const ProgMemoEntry* const e = prog_memo().last; e && e->p == p && memo_usable(p)) {   // (not known over there: told)
        st.unknown++;
        Letter l;
        l.kind = Letter::kProgram, l.program = *e, l.tonemap = prog_memo().tonemap;
        letters.send(l);
    }
    return p;
}
} }   // namespace ah
/// draw()'s program: the helper's where it holds
const Program* ahead_program(const NvnState& s, ProgramKind kind, const uint8_t types[8], const Targets& at) {
    ah::now = nullptr;
    if (!ahead_op) return program_for_fast(s, kind, types);
    if (const uint64_t sign = ah::targets_sign(at.n, at.samples, at.color_format, at.depth_format); sign != ah::sign_now || ah::sign_serial != s.rt_serial || ah::sign_state != &s)
        ah::targets_are(s, at, types, sign);
    ah::st.asked++;
    const ahead::Packet* k = ah::desk.find(ahead_draw_n, ahead_op);
    if (!k) ah::st.missing++;
    else if (k->reg != registrations_generation() || k->targets != ah::sign_now || k->tonemap != (uint8_t)scene_tonemap_on() || at.rt_serial != s.rt_serial) ah::st.refused++, k = nullptr;
    if (!k || !k->program || ah::programs_proof.off() || ah::programs_proof.look()) {
        const Program* const p = ah::find_itself(s, kind, types, k);
        if (k && k->program == p) ah::now = k, ah::now_program = p;
        return p;
    }
    ah::st.taken_programs++;
    ah::now = k;
    return ah::now_program = static_cast<const Program*>(k->program);
}
/// draw()'s pipeline: the helper's where its program was the one drawn, and nothing was let go since
PipeEntry* ahead_pipeline(const Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology topo, const uint8_t types[8]) {
    const ahead::Packet* const k = ah::now;
    ah::now = nullptr;
    if (!k || ah::now_program != &p || k->pipes != pr_epoch.load(std::memory_order_acquire) || pr_sweep_req.load(std::memory_order_relaxed)) return graphics_pipeline(p, s, at, topo, types);
    PipeEntry* const its = static_cast<PipeEntry*>(k->pipeline);
    if (its && !ah::pipelines_proof.off() && !ah::pipelines_proof.look()) return ah::st.taken_pipelines++, its;
    PipeEntry* const pe = graphics_pipeline(p, s, at, topo, types);
    if (its) {
        if (its == pe) ah::pipelines_proof.said(true);
        else ah::wrong(ah::pipelines_proof, "the pipeline", (uint64_t)(uintptr_t)its, (uint64_t)(uintptr_t)pe, &p);
    } else if (k->pipe_key && k->pipes == pr_epoch.load(std::memory_order_acquire)) {
        ah::Letter l;
        l.kind = ah::Letter::kPipeline, l.pipeline = {k->pipe_key, pe, k->pipes};
        ah::letters.send(l);
    }
    return pe;
}
bool ahead_able() { return prog_memo_mode() == 1 && pipe_fast_mode == 1; }
/// (the helper) A job is over
void ahead_helper_did(int64_t draws, int64_t late, int64_t busy_ns, int64_t sleeps) {
    auto& h = ah::told_by_helper;
    ah::count(h.draws, draws), ah::count(h.late, late), ah::count(h.busy_ns, busy_ns), ah::count(h.sleeps, sleeps), ah::count(h.jobs);
}
void ahead_waited(int64_t ns) { ah::st.waited += ns, ah::st.waited_most = std::max(ah::st.waited_most, ns); }
/// Every 600 presents
void ahead_say(double frames) {
    auto& h = ah::told_by_helper;
    const auto take = [&](std::atomic<int64_t>& c) { return (double)c.exchange(0, std::memory_order_relaxed) / frames; };
    const double draws = take(h.draws), late = take(h.late), none = take(h.no_program), memory = take(h.in_memory), rt = take(h.no_targets), pipes = take(h.no_pipeline), busy = take(h.busy_ns) / 1e6,
                 jobs = take(h.jobs), sleeps = take(h.sleeps);
    if (ah::st.asked)
        logf("vk: draws prepared ahead (RX_VK_DRAW_AHEAD), a frame: %.0f that asked for theirs; taken from the helper: %.0f programs, %.0f pipelines; not there yet %.0f, something changed %.0f, "
             "told to it %.0f; waited for at a job's end %.3f ms (%.2f at most); right so far: %lld programs and %lld pipelines compared, %d and %d wrong%s", ah::st.asked / frames, ah::st.taken_programs / frames, ah::st.taken_pipelines / frames,
             ah::st.missing / frames, ah::st.refused / frames, ah::st.unknown / frames, ah::st.waited / 1e6 / frames, ah::st.waited_most / 1e6, (long long)ah::programs_proof.same, (long long)ah::pipelines_proof.same, ah::programs_proof.wrong,
             ah::pipelines_proof.wrong, ah::programs_proof.off() ? ": OFF" : "");
    if (jobs)
        logf("vk: draws prepared ahead, the helper, a frame: %.2f ms in %.1f jobs, its waits for the render thread among them, asleep %.1f times; %.0f draws, %.0f of them begun before it got there; program not known %.0f, chosen by the "
             "game's memory %.0f, targets not known %.0f, pipeline not known %.0f", busy, jobs, sleeps, draws, late, none, memory, rt, pipes);
    ah::st = {};
}
