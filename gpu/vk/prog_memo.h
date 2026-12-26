// (Longshot Trinity v0.8.75, from PC Longshot 4.3's #4274) RX_VK_PROG_MEMO: which program a draw or a dispatch runs, from a table.
// Included once, in vk_draw.cpp before draw(), inside its unnamed namespace (tests/test_prog_memo.py includes it beside stand-ins).
//
// program_for (vk_shader.cpp) remembers the last two picks; any other draw makes the full pick: a hash map, the handles its program's
// answers came from read again and compared, and as often as not their textures' types asked again ("program picks ... with other
// textures": a third to a half of the draws; 2.2 to 2.6 ms of a heavy frame's replay). A mesh draw makes the whole search under
// shader_mu each time. Here, before it:
//   1. the last pick stands while the program, the vertex inputs (state_prog_vattr_gen) and the textures its answers are read from do;
//   2. else a table of 512 x 4 picks a thread, by program, vertex inputs and target types; an entry whose textures changed is kept when
//      the new ones' types answer the same, asked of a byte a texture slot.
// What neither has goes to program_for, as before, and what it says is kept once it is ready.
// =0: program_for alone; =check: every hit compared with program_for, the differences logged
int prog_memo_mode() {
    static const int mode = [] {
        const char* e = getenv("RX_VK_PROG_MEMO");
        if (!e || !*e) return 1;
        if (std::strcmp(e, "check") == 0 || std::strcmp(e, "2") == 0) return 2;
        return env_value_off(e) ? 0 : 1;
    }();
    return mode;
}
/// vk_shader.cpp canonical_answer's strict: every answer compared as it is
bool prog_memo_strict() {
    static const bool s = [] {
        const char* c = getenv("RX_VK_CAPTURE");
        return c && atoi(c) == 0;
    }();
    return s;
}

/// What each texture slot's texture answers (vk_shader.cpp texture_answer): by the slot's version, and in front of it a byte a slot
/// that stands while nothing at all was registered
struct SlotAnswers {
    static constexpr uint32_t kFast = 65536;
    static constexpr uint8_t kUnknown = 0xFE;   // (no answer: a type is below 0x10, with or without 0x80)
    struct Known { uint32_t version = 0; uint8_t answer = 0, set = 0; };
    uint64_t reg = 0;
    uint8_t fast[kFast];
    std::vector<Known> known;
    SlotAnswers() { std::memset(fast, kUnknown, sizeof fast); }
};
TLS_OBJECT(slot_answers, SlotAnswers)

[[gnu::noinline]] uint8_t slot_answer_slow(SlotAnswers& t, uint32_t handle) {
    const uint32_t id = handle & 0xFFFFF;
    const uint32_t version = texture_slot_version((int)id);
    if (id >= t.known.size()) t.known.resize(std::min<size_t>(std::max<size_t>(id + 1, t.known.size() * 2), 1u << 20));
    SlotAnswers::Known& k = t.known[id];
    if (!k.set || k.version != version) {
        nvn_tex nt;
        nvn_view nv;
        bool has_view = false, integer = false;
        if (texture_of((int)id, &nt, &nv, &has_view)) {   // (vk_shader.cpp handle_is_integer: the same formats)
            switch (vk_format(has_view && nv.set_format ? nv.format : nt.d.format).format) {
            case VK_FORMAT_R8_UINT: case VK_FORMAT_R8_SINT: case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8_SINT:
            case VK_FORMAT_R8G8B8A8_UINT: case VK_FORMAT_R8G8B8A8_SINT: case VK_FORMAT_R16_UINT: case VK_FORMAT_R16_SINT:
            case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R16G16_SINT: case VK_FORMAT_R16G16B16A16_UINT:
            case VK_FORMAT_R16G16B16A16_SINT: case VK_FORMAT_R32_UINT: case VK_FORMAT_R32_SINT: case VK_FORMAT_R32G32_UINT:
            case VK_FORMAT_R32G32_SINT: case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SINT:
            case VK_FORMAT_A2B10G10R10_UINT_PACK32: case VK_FORMAT_S8_UINT: integer = true; break;
            default: break;
            }
        }
        k = {version, (uint8_t)((uint8_t)handle_texture_type(handle) | (integer ? 0x80 : 0)), 1};
    }
    if (id < SlotAnswers::kFast) t.fast[id] = k.answer;
    return k.answer;
}

/// A program's answers as they are compared: where each handle is read, and what its texture has to answer
struct MemoAnswer {
    uint16_t stage = 0, desc = 0, off = 0, off2 = 0;
    uint8_t nvn_stage = 0, shift = 0, shift2 = 0, flags = 0, expect = 0, fixed_dim = 0;
};
enum : uint8_t { MA_IMAGE = 1, MA_C2 = 2, MA_PAIR = 4, MA_SHIFT = 8, MA_FIXED = 16, MA_DEPTH = 32 };
struct MemoAnswers {
    std::vector<MemoAnswer> items;
    uint64_t key = 0, variant = 0;
    size_t answers_n = 0;
    uint8_t tex_mask = 0, buf_mask = 0;   // (the stages whose textures alone, and whose buffers too, the handles are read from)
    bool any = false;                     // (read from something else: they stand only while nothing is bound)
    bool skip = false;                    // (an answer that names no descriptor: never kept)
};
TLS_OBJECT(memo_answers_store, std::deque<MemoAnswers>)   // (they stay where they are)
TLS_OBJECT(memo_answers_by, FlatMap<uintptr_t, const MemoAnswers*>)

[[gnu::noinline, gnu::cold]] const MemoAnswers* memo_answers_of(const Program& p) {
    if (auto* s = memo_answers_by().find((uintptr_t)&p);
        s && s->second->key == p.key && s->second->variant == p.variant && s->second->answers_n == p.answers.size())
        return s->second;
    const bool strict = prog_memo_strict();
    MemoAnswers m;
    m.key = p.key, m.variant = p.variant, m.answers_n = p.answers.size();
    for (const Program::Answer& a : p.answers) {
        if (a.stage >= p.stages.size() ||
            a.desc >= (a.image ? p.stages[a.stage].info.image_descriptors.size() : p.stages[a.stage].info.texture_descriptors.size())) {
            m.skip = true;
            break;
        }
        const Stage& st = p.stages[a.stage];
        const bool gfx = st.nvn_stage >= 0 && st.nvn_stage < kNvnStages && st.nvn_stage != 5;
        // (c2's words as c2_read_word has them: the handles' low words)
        const auto c2_word = [](uint32_t off) { return off < 0xA00u && !(off & 7u); };
        MemoAnswer c;
        c.stage = a.stage, c.desc = a.desc, c.nvn_stage = (uint8_t)(gfx ? st.nvn_stage : 0), c.expect = a.type;
        bool c2;
        if (a.image) {
            const auto& d = st.info.image_descriptors[a.desc];
            if (!strict && d.is_integer) {   // (canonical_answer: such an image answers the same whatever is bound)
                switch (d.format) {
                case Shader::ImageFormat::R8_UINT: case Shader::ImageFormat::R16_UINT: case Shader::ImageFormat::R32_UINT:
                case Shader::ImageFormat::R32G32_UINT: case Shader::ImageFormat::R32G32B32A32_UINT: continue;
                default: break;
                }
            }
            c2 = gfx && d.handle_program == ~0U && d.cbuf_index == 2 && c2_word(d.cbuf_offset);
            c.off = (uint16_t)d.cbuf_offset, c.flags = MA_IMAGE;
        } else {
            const auto& d = st.info.texture_descriptors[a.desc];
            if (!strict) {
                const uint8_t dim = c.expect & 0x7f;
                if (d.type_fixed && dim != (uint8_t)Shader::TextureType::Color2DRect && dim != (uint8_t)Shader::TextureType::Buffer)
                    c.expect = (uint8_t)((c.expect & 0x80) | (uint8_t)d.type);
                if (d.is_depth && !d.is_integer) c.expect &= 0x7f;
                c.flags |= (uint8_t)((d.type_fixed ? MA_FIXED : 0) | (d.is_depth && !d.is_integer ? MA_DEPTH : 0));
                c.fixed_dim = (uint8_t)d.type;
            }
            c2 = gfx && tex_desc_memo::c2_can_read(st.nvn_stage, d) && c2_word(d.cbuf_offset) &&
                 (!d.has_secondary || c2_word(d.secondary_cbuf_offset)) && (d.has_secondary || !d.shift_single_word || d.shift_left < 32u);
            c.off = (uint16_t)d.cbuf_offset, c.off2 = (uint16_t)d.secondary_cbuf_offset;
            c.shift = (uint8_t)d.shift_left, c.shift2 = (uint8_t)d.secondary_shift_left;
            c.flags |= (uint8_t)(d.has_secondary ? MA_PAIR : d.shift_single_word ? MA_SHIFT : 0);
        }
        if (c2) c.flags |= MA_C2, m.tex_mask |= (uint8_t)(1u << st.nvn_stage);
        else if (gfx) m.buf_mask |= (uint8_t)(1u << st.nvn_stage);
        else m.any = true;
        m.items.push_back(c);
    }
    auto& store = memo_answers_store();
    store.push_back(std::move(m));
    memo_answers_by()[(uintptr_t)&p] = &store.back();
    return &store.back();
}

/// What the handles of a program's answers are read from, as two words: the same words, the same handles
void memo_sources(const NvnState& s, const MemoAnswers& m, uint64_t out[2]) {
    uint64_t a = 0xcbf29ce484222325ull, b = 0;
    const auto mix = [](uint64_t h, uint64_t v) {
        h = (h ^ v) * 0x9E3779B97F4A7C15ull;
        return h ^ (h >> 32);
    };
    if (!m.any && !m.buf_mask) {   // (nearly every one: one or two stages' textures, their generations as they are)
        const int first = __builtin_ctz(m.tex_mask | 0x100u);
        const uint32_t rest = m.tex_mask & (m.tex_mask - 1u);
        if (!(rest & (rest - 1u))) {
            out[0] = s.tex_gen[first & 7], out[1] = rest ? s.tex_gen[__builtin_ctz(rest)] : 0;
            return;
        }
    }
    const uint64_t* ug = m.buf_mask ? state_ubo_gen(s) : nullptr;
    for (uint32_t k = m.tex_mask | m.buf_mask; k; k &= k - 1u) a = mix(a, s.tex_gen[__builtin_ctz(k)]);
    if (m.any || m.buf_mask) {   // (read from the game's memory as the stream has it now)
        b = mix(mix(1, ub_generation()), memory_capture_view());
        for (uint32_t k = m.buf_mask; k; k &= k - 1u) {
            const int i = __builtin_ctz(k);
            b = mix(mix(b, s.ssbo_gen[i]), ug ? ug[i] : s.bind_gen);
        }
        if (m.any) b = mix(b, s.bind_gen);
    }
    out[0] = a, out[1] = b;
}

/// Whether what is bound now answers a program's questions as it was translated for (vk_shader.cpp still_valid)
[[gnu::noinline]] bool memo_answers_hold(const NvnState& s, const Program& p, const MemoAnswers& m, uint64_t reg) {
    SlotAnswers& t = slot_answers();
    if (t.reg != reg) t.reg = reg, std::memset(t.fast, SlotAnswers::kUnknown, sizeof t.fast);
    for (const MemoAnswer& c : m.items) {
        uint32_t h;
        if (c.flags & MA_C2) [[likely]] {
            h = tex_desc_memo::c2_read_word(s, c.nvn_stage, c.off);
            if (c.flags & MA_PAIR) h = h << c.shift | tex_desc_memo::c2_read_word(s, c.nvn_stage, c.off2) << c.shift2;
            else if (c.flags & MA_SHIFT) h <<= c.shift;
        } else {
            const Stage& st = p.stages[c.stage];
            h = c.flags & MA_IMAGE ? handle_of(s, st, st.info.image_descriptors[c.desc], 0)
                                   : handle_of(s, st, st.info.texture_descriptors[c.desc], 0);
        }
        if (!h) continue;
        const uint32_t id = h & 0xFFFFF;
        uint8_t got = id < SlotAnswers::kFast ? t.fast[id] : SlotAnswers::kUnknown;
        if (got == SlotAnswers::kUnknown) got = slot_answer_slow(t, h);
        if (c.flags & MA_IMAGE) {
            got &= 0x80;
        } else {
            const uint8_t dim = got & 0x7f;
            if ((c.flags & MA_FIXED) && dim != (uint8_t)Shader::TextureType::Color2DRect && dim != (uint8_t)Shader::TextureType::Buffer)
                got = (uint8_t)((got & 0x80) | c.fixed_dim);
            if (c.flags & MA_DEPTH) got &= 0x7f;
        }
        if (got != c.expect) return false;
    }
    return true;
}

struct ProgMemoEntry {
    uint64_t serial = 0, stages = 0, types = 0, inputs = 0, reg = 0, src[2]{};
    const Program* p = nullptr;            // (null: an empty one)
    const MemoAnswers* answers = nullptr;  // (null: it asked nothing)
    uint32_t vattr[16]{};
    int nvattr = 0, kind = 0;
};
struct ProgMemo {
    static constexpr size_t kSets = 512, kWays = 4;
    ProgMemoEntry e[kSets][kWays]{};
    uint8_t recent[kSets]{}, next[kSets]{};
    int tonemap = -1;
    // the last pick: its entry's, and what its program and its vertex inputs were set at
    const ProgMemoEntry* last = nullptr;
    uint64_t last_gen = 0;
    int64_t calls = 0, by_last = 0, by_table = 0, by_types = 0, checked = 0, differ = 0;
};
TLS_OBJECT(prog_memo, ProgMemo)

/// (v1.2.0) What is bound for the pick program_for is making on this thread, for program_pick_decides (vk_draw.cpp): how many of a program's kept variants have
/// to be read for it
thread_local const NvnState* pick_for = nullptr;
struct PickFor {
    explicit PickFor(const NvnState& s) { pick_for = &s; }
    ~PickFor() { pick_for = nullptr; }
};

[[gnu::always_inline]] inline bool memo_usable(const Program* p) {
    return p && p->ready.load(std::memory_order_acquire) && !p->failed;
}

const Program* program_for_fast(const NvnState& s, ProgramKind kind, const uint8_t color_types[8]) {
    const int mode = prog_memo_mode();
    if (mode == 0 || !s.has_prog) return program_for(s, kind, color_types);
    ProgMemo& m = prog_memo();
    if (const int now = scene_tonemap_on() ? 1 : 0; now != m.tonemap) [[unlikely]] {   // (as program_for drops its own)
        m.tonemap = now, m.last = nullptr;
        for (auto& set : m.e)
            for (ProgMemoEntry& e : set) e.p = nullptr;
    }
    if (++m.calls % 4000000 == 0)
        logf("vk: program table: of %lld picks %.1f%% the last one's, %.1f%% from the table, %.1f%% by their textures' types%s", (long long)m.calls,
             100.0 * m.by_last / m.calls, 100.0 * m.by_table / m.calls, 100.0 * m.by_types / m.calls, mode == 2 ? " (each checked)" : "");
    uint64_t types = 0;
    std::memcpy(&types, color_types, 8);
    const uint64_t reg = registrations_generation(), gen = state_prog_vattr_gen(s);
    const Program* hit = nullptr;
    const auto same_sources = [&](const ProgMemoEntry& e) {
        if (!e.answers || e.answers->items.empty()) return true;
        if (e.reg != reg) return false;
        uint64_t src[2];
        memo_sources(s, *e.answers, src);
        return src[0] == e.src[0] && src[1] == e.src[1];
    };
    if (m.last && gen && m.last_gen == gen && m.last->types == types && m.last->kind == (int)kind && memo_usable(m.last->p) &&
        same_sources(*m.last)) {
        m.by_last++;
        hit = m.last->p;
        if (mode == 1) [[likely]] return hit;
    }
    const uint64_t serial = s.prog.serial;
    uint64_t stages = (uint64_t)s.prog.nstage << 32 | s.prog.magic;
    for (int i = 0; i < 6; i++) stages = stages * 1099511628211ull ^ s.prog.sd[i].data ^ (s.prog.sd[i].control << 1);
    // (a graphics program is made for its vertex inputs: all 16 words and their count, as program_for's own key has them)
    const bool graphics = kind == ProgramKind::Graphics;
    uint64_t inputs = 0;
    if (graphics) {
        inputs = (uint64_t)(uint32_t)s.nvattr + 0x9E37;
        for (int i = 0; i < 16; i++) inputs = (inputs ^ s.vattr[i]) * 1099511628211ull;
    }
    uint64_t h = (serial ^ inputs ^ types * 0x9E3779B97F4A7C15ull ^ (uint64_t)(int)kind << 2) * 0xBF58476D1CE4E5B9ull;
    const size_t set = (size_t)(h >> 32) & (ProgMemo::kSets - 1);
    const auto same_key = [&](const ProgMemoEntry& e) {
        return e.p && e.serial == serial && e.stages == stages && e.types == types && e.inputs == inputs && e.kind == (int)kind &&
               (!graphics || (e.nvattr == s.nvattr && std::memcmp(e.vattr, s.vattr, sizeof e.vattr) == 0));
    };
    const auto keep = [&](ProgMemoEntry& e, size_t way) {   // (what it stands on now)
        e.reg = reg;
        if (e.answers) memo_sources(s, *e.answers, e.src);
        m.recent[set] = (uint8_t)way, m.last = &e, m.last_gen = gen;
    };
    if (!hit) {
        for (size_t k = 0; k < ProgMemo::kWays; k++) {
            const size_t way = (m.recent[set] + k) & (ProgMemo::kWays - 1);
            ProgMemoEntry& e = m.e[set][way];
            if (!same_key(e) || !memo_usable(e.p)) continue;
            if (same_sources(e)) m.by_table++;
            else if (memo_answers_hold(s, *e.p, *e.answers, reg)) m.by_types++;
            else continue;   // (another variant of the same program may be in the next way)
            hit = e.p;
            keep(e, way);
            break;
        }
        if (hit && mode == 1) [[likely]] return hit;
    }
    const PickFor picking(s);
    const Program* p = program_for(s, kind, color_types);
    if (hit) {   // (RX_VK_PROG_MEMO=check)
        m.checked++;
        if (hit != p && m.differ++ < 16)
            logf("vk: RX_VK_PROG_MEMO=check: the table has %016llx, the pick is %016llx", (unsigned long long)hit->key,
                 (unsigned long long)(p ? p->key : 0));
        if (m.checked % 1000000 == 0)
            logf("vk: RX_VK_PROG_MEMO=check: %lld picks checked, %lld different", (long long)m.checked, (long long)m.differ);
        return p;
    }
    if (!memo_usable(p)) return p;
    const MemoAnswers* answers = p->answers.empty() ? nullptr : memo_answers_of(*p);
    // (what is bound now asked again: the pick gives a variant still being translated for whatever is bound, and that one may be ready
    // by here. Kept as it came, it stood for textures it was not made for. PC Longshot's table has no such look)
    if (answers && (answers->skip || !memo_answers_hold(s, *p, *answers, reg))) return p;
    size_t way = ProgMemo::kWays;
    for (size_t k = 0; k < ProgMemo::kWays && way == ProgMemo::kWays; k++)
        if (!m.e[set][k].p || (m.e[set][k].p == p && same_key(m.e[set][k]))) way = k;
    if (way == ProgMemo::kWays) {   // (not the one just used)
        way = m.next[set] & (ProgMemo::kWays - 1);
        if (way == m.recent[set]) way = (way + 1) & (ProgMemo::kWays - 1);
        m.next[set] = (uint8_t)(way + 1);
    }
    ProgMemoEntry& e = m.e[set][way];
    e.serial = serial, e.stages = stages, e.types = types, e.inputs = inputs, e.p = p, e.answers = answers, e.kind = (int)kind;
    e.nvattr = graphics ? s.nvattr : 0;
    if (graphics) std::memcpy(e.vattr, s.vattr, sizeof e.vattr);
    keep(e, way);
    return p;
}
