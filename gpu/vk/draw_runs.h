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
//   - before the frame's tail (console_order.h): there each bind may be a copy, and each draw goes the whole way (until v1.4.1, below).
// A texture may be another when the texture memo knows it, neither it nor the one before is drawn to or a depth texture (those have layouts, and passes that end
// for them), and both answer the program's translation the same. The way a mesh is culled, its depth bias, strides, viewport or stencil words may be others too:
// the pipeline is looked up and the dynamic state set by the same functions the whole way calls.
//
// It proves itself as it runs: the first draws of a session, the first of each program and one in 64 (in 256 once 5,000 of its kind were equal, in 1,024 after 20,000, in 4,096
// after 200,000) go the whole way, with what the short way would have bound worked out before, and the two are compared (RunCheck). The third difference among 1,000 turns the
// short way off for that kind of draw for the session, the third of a program where one in 500 of its own differed for that program; each has a line that says what differed. (v1.4.6: one in some 100,000 differed in the played logs, in a buffer or the
// indices, by a chance the check did not know of: the game's memory bound again as another buffer over the same place between the two looks, or a pointer written between them)
//
// (v1.1.0) A draw need not be like the one right before it. In Kokiri Forest's heaviest view 2,300 of 4,300 draws still went the whole way, ~5 us each against ~1, and
// the counts of a recorded play say why: a quarter of them drew in a pass where something reads one of its own targets (the depth its fog and water are drawn against), a
// sixth had more descriptors than can be pushed (the lit ones: a set each), a sixth came back to a state another draw had interrupted, a quarter to a program. So:
//   - each way of drawing met in a pass is kept (DrawRun) until the pass ends, and a draw that comes back to one binds that one's pipeline, state, constants and all its
//     descriptors again, with what changed since brought up to date by the same code (a jump, below);
//   - a program with too many descriptors to push gets its set from the recording's pool, filled from the ones kept;
//   - a draw may read a target of its pass that it does not write: where the whole way has nothing to do for it (draw_hazards), it has nothing for the ones after it either;
//   - a handle read from memory is read again only when something it is read through is another.
// RX_VK_DRAW_RUNS=0: off; 1: draws with a depth target alone; 2: with colour targets too; 3: and of programs that follow pointers; 4: and with sets; 5: and that read a
// target of their pass; 6: and coming back to one before the last; 7: and to one of an earlier pass; 8: and in the frame's tail; 9: and with tables of textures; 10 (the
// default): and the first of their pass.
// HOS_AB=RX_VK_DRAW_RUNS=3 measures it within one run
//
// (v1.4.1) At the entrance of Kokiri Forest 1,350 of 4,400 draws a frame still went the whole way, ~7 us each against 1.2, two thirds of the render thread's draws. The counts
// of a played log say why: 430 for a texture, 360 because their pass had seen none of their kind yet, though the pass before it, or the frame before, had them all. So:
//   - a way of drawing is kept when its pass ends (up to 1,024 of them). A draw that comes back to one from another pass asks again for what hung on that pass, with the
//     functions the whole way asks: which program and pipeline, every texture, which of the targets it reads and writes, how the depth is held (run_renew). Everything it
//     binds is then sent whole, as for any jump. The first draw of each pass goes the whole way: it begins it;
//   - in the frame's tail (175 draws: the picture's last passes, the interface) each bind may be a copy made as the draw is recorded: every buffer, stream and index of a draw
//     there is asked for anew, by the functions the whole way asks, whatever stands;
//   - a character's textures are looked for where the whole way keeps them: since v1.3.1 they are never put off to a later frame, and are kept beside the others' for that. The
//     short way did not know, and each of its draws went the whole way (most of the 430);
//   - a texture may be one the GPU has drawn, or a depth texture that lies ready to be read, as long as the open pass does not draw into it; nothing bound where another
//     draw has a texture, or the other way round, and one of another type, go by the program's own answers (memo_answers_hold): its translation is right for them or it is not
//
// (v1.4.5) What was left at that entrance: 360 draws a frame, half of them for "tables". A thing that lights shine on has a table of 64 textures, the lights' shadow maps, of
// which its pixels pick by a light's number (RunTable). The whole way runs the table's program for each light, looks 64 handles up, each with its sampler, and compares them all, at
// every draw, and they are the same for all that is lit. So a table is asked for once while nothing it is read from changed, and lies once for all the ways that have it (mode 9).
// A texture array read at a constant place is that many textures. And the log names the programs that still go the whole way, and what for (draw_runs_programs)
//
// (v1.4.6) A frame has some 200 passes, and the first draw of each went the whole way: a hundred a frame in every place, most of them the only one of their pass (the picture's bloom,
// its blurs, its shadows' masks). Now a pass's first draw finds its way as any that comes back to one does, and then begins the pass as draw() does between its descriptors and its
// binds, by the same functions (run_open). Two more things kept draws from their ways: a book that was full forgot them all, every sixteenth frame at that entrance (RunBook), and
// two translations of one program, drawn in turn into targets of two sorts, took each other's place (run_find)
namespace {
enum RunKind : uint8_t { kRunDepth, kRunColour, kRunFollow, kRunSets, kRunReads, kRunJump, kRunAgain, kRunLate, kRunTabled, kRunOpens, kRunKinds };   // (kRunJump: whatever it is, not like the draw before it; kRunAgain: from an earlier pass; kRunLate: in the frame's tail; kRunOpens: the first of its pass)
enum RunWhy : uint8_t { kRunFirst, kRunProgram, kRunPass, kRunCall, kRunState, kRunSlots, kRunTexture, kRunBuffer, kRunTail, kRunSeldom, kRunCheck, kRunImages, kRunWrites, kRunTables, kRunMany,
                        kRunFeedback, kRunHazard, kRunKept, kRunOther, kRunAnswer, kRunPlace, kRunLayout, kRunDiffered, kRunWhys };
const char* const kRunWhy[kRunWhys] = {"the first of its kind in the pass", "another program", "another pass", "another call", "another state", "textures registered or gone",
                                       "a texture not known yet", "a buffer not bound", "in the frame's tail", "its kind seldom comes again", "compared", "images", "buffers written",
                                       "tables", "too many descriptors", "it reads a target it writes", "a target of the pass read by one and written by another", "not as it was left", "other",
                                       "a texture that asks for another translation", "a texture the pass draws into, or not ready to be read", "the depth held another way", "its program differed before"};

/// One descriptor of a run's program, 24 bytes of what is pushed: what it is, the same at each draw
struct RunBuf {
    enum : uint8_t { kUniform, kStorage, kTexture };
    static constexpr uint32_t kNoWord = ~0u;
    const Stage* st;
    const Shader::TextureDescriptor* tex;
    uint32_t offset;      // (a storage buffer's words in its bank; a uniform buffer's: how far its program's buffers' addresses lie in it, 0 unless it follows pointers)
    uint32_t word;        // (a texture whose handle is one word of the state as it is: where; else kNoWord)
    uint8_t kind, ns, index;
    bool c2;              // (a texture whose handle is a word of the driver's bank: it moves only with the stage's tex_gen)
    bool nothing;         // (its word is a buffer's address: no texture is bound for it, whatever it says)
    bool picked;          // (a storage buffer whose address may be bare: Info::native_global_bounds)
    bool c0;              // (a storage buffer the game bound: its address and size are the state's own)
    bool asked;           // (a texture whose handle is read from memory at each draw: what it is read through is not known)
    uint8_t through[2];   // (or the uniform buffers it is read through, 0: none)
    uint8_t element;      // (which of a texture array's)
};
/// What a buffer was made from last; for a texture whose handle is read from memory, the two uniform buffers that led to it
struct RunAt { uint64_t addr, size, from, from_size; };
/// (v1.4.5) A handle table's textures (Shader::TextureDescriptor::handle_program with more elements than one): what its program says of each, and what those name
struct RunTable {
    static constexpr uint32_t kMost = 64;
    uint32_t handle[kMost] = {};
    uint32_t first = 0;                       // (its first element's, even where the table's own count is 0: a program's translation goes by that one)
    uint32_t count = 0;
    VkImageViewType type{};
    bool depth = false;
    uint32_t version = 0;                     // (another each time `packed` is)
    uint64_t turn = 0;                        // (when it was asked for last)
    // (in which pass and submission its textures were ready to be read as they are, and what was registered and gone then)
    int64_t pass = -1;
    uint64_t registered = 0, destroyed = 0, samplers = 0;
    uint32_t epoch = 0;
    alignas(32) uint8_t packed[kMost * 24] = {};   // (as a template takes them)
};
/// A program's table: where it lies among its descriptors, and what it is found by
struct RunShapeTable {
    static constexpr uint32_t kIn = 6;
    const Stage* st = nullptr;
    const Shader::TextureDescriptor* tex = nullptr;
    uint64_t code = 0;                        // (its program's words, a storage buffer by which one of its own it is; its type and size)
    uint32_t before = 0;                      // (how many of the plain descriptors come before it)
    uint8_t ns = 0, n = 0;
    bool asked = false;                       // (it is read by something else: its program is run at each draw)
    struct { uint32_t index, offset; bool storage; } in[kIn] = {};   // (words, and storage buffers' places and sizes)
};
/// What a program's runs need to know of it, worked out once
struct RunShape {
    static constexpr uint32_t kMost = 64, kTables = 2, kUnits = kMost + kTables * RunTable::kMost;
    uint64_t key = 0, variant = 0;
    int never = -1;       // (a RunWhy: it has something no run can bind)
    uint32_t n = 0, uniforms = 0, storages = 0;
    uint64_t textures = 0, buffers = 0;       // (which of them are, one bit each; and which buffers are to be looked at for each draw)
    uint64_t c2[5]{}, from_memory = 0;        // (the textures by where their handles are: the stage's own bindings; memory, asked for each draw)
    bool follows = false;                     // (it reads the game's memory by pointers)
    bool each_pass = false;                   // (draw() does something of its own for it, by its key: not kept for another pass)
    const MemoAnswers* answers = nullptr;     // (what its translation asked of its textures: prog_memo.h, found once)
    uint32_t begun = 0, drawn = 0, checks = 0, differ = 0;   // (differ: of its checks, for all of a session)
    int64_t pass = -1;                        // (the last it was drawn in)
    uint32_t tables = 0, units = 0;           // (its handle tables; its descriptors in all, theirs among them)
    RunBuf buf[kMost];
    RunShapeTable table[kTables];
    uint32_t whole = 0, whys[kRunWhys] = {};  // (since the last log: its draws that went the whole way, and what for)
    /// Where a plain descriptor lies in what the template takes, in descriptors
    uint32_t unit(uint32_t i) const {
        uint32_t at = i;
        for (uint32_t j = 0; j < tables; j++)
            if (i >= table[j].before) at += table[j].tex->count;
        return at;
    }
};
TLS_OBJECT(run_shapes, FlatMap<uintptr_t, RunShape*>)
TLS_OBJECT(run_shapes_store, std::deque<RunShape>)   // (they stay where they are)

/// One way of drawing: a program in a state, and what its last draw bound
struct DrawRun {
    // (the state but the bound buffers: blending, depth, polygons, vertex inputs and strides; viewport, scissor, stencil, bias and what is enabled)
    static constexpr size_t kAt1 = offsetof(NvnState, blend), kTo1 = offsetof(NvnState, vbuf);
    static constexpr size_t kAt2 = offsetof(NvnState, viewport), kTo2 = offsetof(NvnState, copy_stride);
    RunKind kind = kRunDepth;
    int prim = 0;
    VkPrimitiveTopology topo{};
    uint32_t n = 0;
    uint32_t no = 0;                    // (its place in the book)
    uint16_t writes = 0, samples = 0;   // (its targets, as draw_hazards has them: a bit each, 8 the depth)
    Program* p = nullptr;
    RunShape* shape = nullptr;
    PipeEntry* entry = nullptr;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkDescriptorUpdateTemplate tpl = VK_NULL_HANDLE;
    uint64_t prog_gen = 0;
    uint64_t stamp = 0, updates = 0, view = 0, co_writes = 0;   // (what the buffers' places stand by)
    uint64_t registered = 0, destroyed = 0, samplers = 0;       // (and the textures')
    uint32_t epoch = 0;
    int64_t pass = -1;                  // (v1.4.1: the pass it was last right for, and the targets set there: the game may set the same ones again, seen otherwise; and the recording)
    uint64_t rt_serial = 0, recording = 0;
    uint64_t tex_gen[kNvnStages]{};
    nvn_prog prog{};
    uint8_t state1[kTo1 - kAt1], state2[kTo2 - kAt2];
    // (each descriptor's, by its place in the shape; what a draw asks of one lies close together)
    uint64_t movable = 0, placed = 0, noted = 0;   // (a texture another may take the place of; a buffer: what it was made from is kept; it is read where it lies, and says so for each draw)
    uint64_t fresh = 0;                 // (the buffers its last draw asked for anew: RunCheck)
    uint32_t handle[RunShape::kMost];
    alignas(32) uint8_t packed[RunShape::kMost * 24];   // (as the program's template takes them)
    RunAt at[RunShape::kMost];
    uint64_t banks[RunShape::kMost];               // (a handle read from memory: the stage's ssbo_gen)
    RunTable* table[RunShape::kTables] = {};       // (its tables, as they were sent last)
    uint32_t table_version[RunShape::kTables] = {}, table_first[RunShape::kTables] = {};
};
/// (v1.4.4) Where a way is kept, by its program and the targets bound, for its lines to be asked for before its draw reads them. A frame of Kokiri Forest comes back 1,500 times
/// to one of several hundred, each time to ~30 lines that went cold since. The second thread (ahead_draw.h), some draws ahead on a core that shares its last cache with the render
/// thread's, asks for them; the render thread asks once more as the program is bound, before the draw's textures and buffers are. Both only ask: nothing is read of a way
/// here and nothing is decided by a place, an old or a wrong one costs the asking. (No way is given back while the thread runs, and a prefetch faults nowhere)
struct alignas(64) RunPlace {
    std::atomic<uint64_t> key{0};
    std::atomic<const DrawRun*> way[2]{};   // (the last one drawn, and the one before it)
    std::atomic<const RunShape*> shape{nullptr};
    std::atomic<uint32_t> n{0};             // (its descriptors)
};
RunPlace run_places[2048];
inline uint64_t run_targets_key(const nvn_p_set_rt& rt) {
    uint64_t h = 0x9E3779B97F4A7C15ull + (uint32_t)rt.n;
    const auto add = [&](uint64_t v) { h = (h ^ v) * 0xBF58476D1CE4E5B9ull, h ^= h >> 31; };
    const auto view = [&](const nvn_view& v) {
        uint64_t w[2];
        static_assert(sizeof v == sizeof w);
        std::memcpy(w, &v, sizeof w), add(w[0]), add(w[1]);
    };
    for (int i = 0; i < rt.n && i < 8; i++) {
        add((uint64_t)(uintptr_t)rt.color[i]);
        if (rt.has_cview[i]) view(rt.cview[i]);
    }
    add((uint64_t)(uintptr_t)rt.depth);
    if (rt.has_dview) view(rt.dview);
    return h;
}
inline uint64_t run_place_key(uint64_t serial, uint64_t targets) { return ((serial * 0x94D049BB133111EBull ^ targets) * 0x9E3779B97F4A7C15ull) | 1; }
inline RunPlace& run_place(uint64_t key) { return run_places[key >> 53]; }
/// The render thread drew this way last
inline void run_place_is(uint64_t key, const DrawRun* r) {
    RunPlace& at = run_place(key);
    const DrawRun* const was = at.way[0].load(std::memory_order_relaxed);
    if (at.key.load(std::memory_order_relaxed) != key) {
        at.way[1].store(nullptr, std::memory_order_relaxed);
        at.key.store(key, std::memory_order_relaxed);
    } else if (was == r) {
        return;
    } else {
        at.way[1].store(was, std::memory_order_relaxed);
    }
    at.way[0].store(r, std::memory_order_relaxed), at.shape.store(r->shape, std::memory_order_relaxed), at.n.store(r->n, std::memory_order_relaxed);
}
/// The lines a draw that comes back to it reads: what it is and stands by, the state, its descriptors and what they were made from; and its program's shape
inline void run_place_ask(uint64_t key, int ways) {
    const RunPlace& at = run_place(key);
    if (at.key.load(std::memory_order_relaxed) != key) return;
    const size_t n = std::min(at.n.load(std::memory_order_relaxed), RunShape::kMost);
    const auto lines = [](const void* p, size_t from, size_t bytes) {
        for (size_t o = from & ~(size_t)63; o < from + bytes; o += 64) __builtin_prefetch(static_cast<const char*>(p) + o);
    };
    if (const RunShape* const sh = at.shape.load(std::memory_order_relaxed)) lines(sh, 0, offsetof(RunShape, buf) + n * sizeof(RunBuf));
    for (int i = 0; i < ways; i++) {
        const DrawRun* const r = at.way[i].load(std::memory_order_relaxed);
        if (!r) return;
        // (v1.4.9: not the state, a dozen lines: it is told by its number, which the book has)
        lines(r, 0, offsetof(DrawRun, prog)), lines(r, offsetof(DrawRun, movable), offsetof(DrawRun, handle) - offsetof(DrawRun, movable) + n * 4);
        lines(r, offsetof(DrawRun, packed), n * 24), lines(r, offsetof(DrawRun, at), n * sizeof(RunAt));
    }
}
/// (v1.4.9) A state in 64 bits: all that a way holds of one (state1, state2) and its program's words, what run_state_same and the program's compare say yes to. A way was found by
/// comparing the bytes themselves, 752 of them, with each of its program's ways until one was the same: every one lay cold, 5 KB from the next, and what was compared most often was
/// another. 3.6 % of the render thread's time in Kokiri Forest (v1.4.8's samples). The book keeps each way's number beside its program, so the others are passed over in the cache.
/// Two states with one number are drawn alike: one in 2^64 a pair, and a draw in sixty is compared whole all the same (RunCheck). (wyhash's mixing, by Wang Yi, in the public domain)
struct RunHash {
    uint64_t a = 0x2d358dccaa6c78a5ull, b = 0x8bb84b93962eacc9ull, c = 0x4b33a62ed433d4a3ull;
    static uint64_t mix(uint64_t x, uint64_t y) {
        const unsigned __int128 m = (unsigned __int128)x * y;
        return (uint64_t)m ^ (uint64_t)(m >> 64);
    }
    static uint64_t word(const uint8_t* p) {
        uint64_t v;
        std::memcpy(&v, p, 8);
        return v;
    }
    void add(const void* from, size_t n) {
        const uint8_t* p = static_cast<const uint8_t*>(from);
        for (; n >= 48; p += 48, n -= 48) {
            a = mix(word(p) ^ 0x8ebc6af09c88c6e3ull, word(p + 8) ^ a);
            b = mix(word(p + 16) ^ 0x589965cc75374cc3ull, word(p + 24) ^ b);
            c = mix(word(p + 32) ^ 0x1d8e4e27c47d124full, word(p + 40) ^ c);
        }
        for (; n >= 16; p += 16, n -= 16) a = mix(word(p) ^ 0x8ebc6af09c88c6e3ull, word(p + 8) ^ a);
        if (n) {
            uint64_t rest[2] = {};
            std::memcpy(rest, p, n);
            b = mix(rest[0] ^ 0x589965cc75374cc3ull ^ n, rest[1] ^ b);
        }
    }
    uint64_t end() const { return mix(a ^ 0x2d358dccaa6c78a5ull, mix(b ^ 0x8bb84b93962eacc9ull, c ^ 0x4b33a62ed433d4a3ull)); }
};
inline uint64_t run_state_hash(const NvnState& s) {
    const uint8_t* const now = reinterpret_cast<const uint8_t*>(&s);
    RunHash h;
    h.add(&s.prog, sizeof s.prog), h.add(now + DrawRun::kAt1, DrawRun::kTo1 - DrawRun::kAt1), h.add(now + DrawRun::kAt2, DrawRun::kTo2 - DrawRun::kAt2);
    return h.end();
}
/// The ways of drawing met: in the open pass, and (v1.4.1) in the ones before it
struct RunBook {
    static constexpr uint32_t kWays = 1024, kHeads = 256;
    bool on = false;              // (there are some)
    DrawRun* cur = nullptr;       // (the one the draw before went; none after a draw that went the whole way)
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    int64_t pass = -1;
    uint64_t rt_serial = 0, recording = 0;
    // (v1.4.6: a book that is full gives back the quarter drawn longest ago. It forgot them all: at the entrance of Kokiri Forest some 60 a frame are new, so every sixteenth frame
    // went through the few hundred it needs the whole way again, three or four milliseconds more in that one)
    uint32_t used = 0, spares = 0;      // (places taken so far; those of them given back)
    std::vector<std::unique_ptr<DrawRun>> ways;
    uint16_t spare[kWays];
    int64_t pass_of[kWays];             // (the pass each was drawn in last; and that one's targets, by what a translation goes by)
    uint64_t sort_of[kWays];
    uint64_t state_of[kWays];           // (v1.4.9: and the state it stands in, run_state_hash)
    // (v1.4.4: found by a list of their programs that stays in the cache. A way is ~5 KB, 1,024 of them 5 MB: the list went through the ways themselves, each step a wait
    // for the memory, and the four or so that share a head were most often other programs'. 11 % of the render thread's time at 4,200 draws a frame, v1.4.2's samples)
    struct Head { uint64_t turn = 0; int32_t first = -1; } heads[kHeads];
    uint64_t serial_of[kWays];    // (by number: the program, the primitive, and the next one of its head's)
    int32_t prim_of[kWays], next_of[kWays];
    uint64_t turn = 1;
    // (what the draw before's way has of these: asked first at every draw)
    uint64_t cur_serial = 0, cur_gen = 0;
    int cur_prim = -1;
    uint64_t targets_key = 0, sort = 0;      // (of the pass's: run_places; and of what sort they are: run_targets_sort)
    const DrawRun* placed = nullptr;
    void stands(DrawRun* r) {
        cur = r, cur_serial = r->prog.serial, cur_gen = r->prog_gen, cur_prim = r->prim;
        if (r != placed) placed = r, pass_of[r->no] = pass, sort_of[r->no] = sort, run_place_is(run_place_key(cur_serial, targets_key), r);
    }
    // (the vertex streams bound, whichever way: they do not hang on the program)
    NVNbufferRange vbuf[16]{};
    uint32_t strides[16]{};
    uint64_t vb_stamp = ~0ull;
    bool complete = false;        // (every one of them bound)
    // (the last draw that went the whole way: its program and pass, for the second in a row; what it was, for RunCheck; why)
    const Program* last = nullptr;
    const PipeEntry* whole_entry = nullptr;
    int64_t last_pass = -1;
    uint64_t whole_n = 0;         // (how many have, so far)
    uint16_t whole_writes = 0, whole_samples = 0;
    RunWhy why = kRunFirst;

    static uint32_t head_of(uint64_t serial) { return (uint32_t)(serial * 0x9E3779B97F4A7C15ull >> 56); }
    static_assert(kHeads == 256);
    int first(uint64_t serial) const { const Head& h = heads[head_of(serial)]; return h.turn == turn ? h.first : -1; }
    /// How many there are
    uint32_t live() const { return used - spares; }
    /// Number i is found by its program from here on
    void link(uint32_t i, uint64_t serial, int prim) {
        Head& h = heads[head_of(serial)];
        serial_of[i] = serial, prim_of[i] = prim, next_of[i] = h.turn == turn ? h.first : -1;
        h = {turn, (int32_t)i};
    }
    /// Those drawn longest ago make room: a quarter of them, and never one of the open pass (what a draw goes on from is one of those)
    void give_back() {
        int64_t of[kWays];
        std::copy(pass_of, pass_of + used, of);
        std::nth_element(of, of + used / 4, of + used);
        const int64_t old = std::min(of[used / 4], pass - 1);
        turn++;
        for (uint32_t i = 0; i < used; i++) {
            if (pass_of[i] <= old) spare[spares++] = (uint16_t)i;
            else link(i, serial_of[i], prim_of[i]);
        }
    }
    /// A place for another way: nothing of what lies there is anyone's. Taken once the way is whole. Null: every one of them is of the open pass
    DrawRun* place() {
        if (!spares && used == kWays) give_back();
        if (spares) return ways[spare[spares - 1]].get();
        if (used == kWays) return nullptr;
        if (used == ways.size()) ways.push_back(std::make_unique<DrawRun>()), ways.back()->no = used;
        return ways[used].get();
    }
    /// The way made in the place that was given is one of them from here on
    void take(const DrawRun* r, uint64_t serial, int prim) {
        if (spares) spares--;
        else used++;
        link(r->no, serial, prim);
    }
    /// None is kept from here on
    void forget() { on = false, cur = nullptr, used = spares = 0, turn++, vb_stamp = ~0ull; }
    /// Another pass, or another part of the recording: what is bound is not known, and the ways are to be renewed
    void turn_to(VkCommandBuffer c, int64_t p, uint64_t serial, uint64_t targets, uint64_t what) {
        cur = nullptr, placed = nullptr, vb_stamp = ~0ull, cmd = c, pass = p, rt_serial = serial, targets_key = targets, sort = what;
    }
};
TLS_OBJECT(run_book, RunBook)

struct {
    int64_t drawn[kRunKinds] = {}, checked[kRunKinds] = {}, moved = 0, restated = 0, whole = 0, left_out = 0, kept = 0, read = 0, unread = 0, renewed = 0, why[kRunWhys] = {};   // (since the last log)
    int64_t all_checked[kRunKinds] = {}, all_equal[kRunKinds] = {}, differ[kRunKinds] = {}, differ_at[kRunKinds][2] = {}, between = 0;   // (between: written, or bound as another, between the two looks)
    int64_t tables = 0, tables_asked = 0, tables_ready = 0;   // (draws' tables; those whose program was run for it; those whose textures were looked up)
    int64_t fresh[8] = {}, other_ways = 0;                    // (ways kept that there was none for, by what was new of them: kRunNew; draws that found another translation's)
    uint32_t turn = 0, tries = 0, one_in[kRunKinds] = {63, 63, 63, 63, 63, 63, 63, 63, 63, 63};
    bool broken[kRunKinds] = {};
} run_st;
int g_draw_runs = 0;   // (this recording's RX_VK_DRAW_RUNS: draw_runs_begin_recording)

/// Why the draw in hand goes the whole way (counted at its end, draw_run_begin)
inline bool run_no(RunBook& bk, RunWhy w) { return bk.why = w, false; }
inline bool runs_on(int kind) { return g_draw_runs > kind && !run_st.broken[kind]; }

/// A recording begins (after the switches it goes by were read for it)
void draw_runs_begin_recording() {
    static const int env = [] {
        const char* e = getenv("RX_VK_DRAW_RUNS");
        int mode = !e || !*e ? 10 : env_value_off(e) ? 0 : std::clamp(atoi(e), 1, 10);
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
                 mode == 1   ? "with a depth target alone"
                 : mode == 2 ? "with colour targets too"
                 : mode == 3 ? "with colour targets and of programs that follow pointers too"
                 : mode == 4 ? "of every kind but those that read a target of their pass, while they are alike"
                 : mode == 5 ? "of every kind, while they are alike"
                 : mode == 6 ? "of every kind, and back to one met before in the pass"
                 : mode == 7 ? "of every kind, and back to one met before, in the pass or an earlier one"
                 : mode == 8 ? "of every kind, back to one met before, in the pass or an earlier one, and in the frame's tail"
                 : mode == 9 ? "of every kind, back to one met before, in the pass or an earlier one, in the frame's tail, and with tables of textures"
                             : "of every kind, back to one met before, in the pass or an earlier one, in the frame's tail, with tables of textures, and the first of a pass");
        return mode;
    }();
    RunBook& bk = run_book();
    bk.on = false, bk.recording++, bk.turn_to(VK_NULL_HANDLE, -1, 0, 0, 0);
    const int v = env && host && host->ab_value ? std::clamp(host->ab_value("RX_VK_DRAW_RUNS", env), 0, 10) : env;
    const bool able = push_packed_on() && draw_overhead_lean_mode == 1 && tex_desc_memo_mode == 1 && ubo_ssbo_fast_mode == 1 && !checkpoints_on() && !reactive::wanted();
    g_draw_runs = able ? v : 0;
    bk.on = g_draw_runs > kRunOpens && bk.live();   // (its first draw may be one of those kept)
}

/// What a texture's handle answers the program's translation (prog_memo.h)
inline uint8_t run_answer(SlotAnswers& t, uint32_t handle) {
    const uint32_t id = handle & 0xFFFFF;
    const uint8_t a = id < SlotAnswers::kFast ? t.fast[id] : SlotAnswers::kUnknown;
    return a != SlotAnswers::kUnknown ? a : slot_answer_slow(t, handle);
}

}   // namespace
const Program* ahead_program(const NvnState& s, ProgramKind kind, const uint8_t types[8], const Targets& at);   // (ahead_draw.h, below: the pick draw() makes)
PipeEntry* ahead_pipeline(const Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology topo, const uint8_t types[8]);
namespace {
/// Whether a way's program is the one for what is bound now, whichever textures those are (memo_answers_hold: what the whole way takes a kept program by)
[[gnu::noinline]] bool run_holds(const NvnState& s, const DrawRun& r, uint64_t registered) {
    RunShape& sh = *r.shape;
    if (!sh.answers) sh.answers = memo_answers_of(*r.p);
    return !sh.answers->skip && memo_answers_hold(s, *r.p, *sh.answers, registered);
}
/// Which of the open pass's targets a texture is, a bit each, 8 the depth (draw_hazards)
inline uint16_t run_target_bits(const Texture* t) {
    uint16_t bits = 0;
    for (int i = 0; i < cached_targets.n; i++)
        if (cached_targets.color[i] == t) bits |= (uint16_t)(1u << i);
    return cached_targets.depth == t ? bits | 1u << 8 : bits;
}
/// Whether a texture just looked up can be read in the open pass as it is, and which of its targets it is. Not one the whole way does something for first: a depth twin
/// not read yet, a depth texture in another layout, the scene while an upscaler waits for its first reader
/// opens: the pass is only to begin: a depth texture in another layout is brought over before that
inline bool run_readable(const tex_desc_memo::HitResult& hr, uint16_t& targets, bool opens = false) {
    if (draw_overhead_lean::image_unbindable(hr.img, dev.null_descriptor)) return false;
    if (const Texture* const t = hr.depth_tex) {
        if (!opens && t->layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL) return false;
        if (cached_targets.depth == t) targets |= 1u << 8;
    }
    if (const Texture* const t = hr.sampled_tex) {
        if (depth_twin_pending(t) || temporal_scene_waits(t)) return false;
        targets |= run_target_bits(t);
    }
    return true;
}

/// What a texture's handle that lies in memory is read through
void run_read_through(const Shader::Info& in, const Shader::TextureDescriptor& t, RunBuf& b) {
    const auto through = [&](uint32_t index) {
        if (index < 3 || b.through[0] == index || b.through[1] == index) return;   // (the stage's banks are its bindings': tex_gen and ssbo_gen; c1 stays as it is)
        if (index >= 3 + 16 || b.through[1]) b.asked = true;
        else b.through[b.through[0] ? 1 : 0] = (uint8_t)index;
    };
    if (t.handle_program == ~0u) {
        through(t.cbuf_index);
        if (t.has_secondary) through(t.secondary_cbuf_index);
        return;
    }
    if (t.handle_program >= in.handle_programs.size()) return void(b.asked = true);
    const auto& code = in.handle_programs[t.handle_program];
    for (size_t pc = 0; pc < code.size();) {
        const auto op = static_cast<Shader::HandleOp>(code[pc++]);
        const uint32_t v = pc < code.size() ? code[pc] : ~0u;
        switch (op) {   // (its operands: EvaluateHandleProgram)
        case Shader::HandleOp::Cbuf: through(v), pc += 2; break;
        case Shader::HandleOp::CbufDynamic: through(v), pc++; break;
        case Shader::HandleOp::Storage:
            if (v < in.storage_buffers_descriptors.size()) through(in.storage_buffers_descriptors[v].cbuf_index);
            else b.asked = true;
            pc++;
            break;
        case Shader::HandleOp::Immediate: case Shader::HandleOp::Tee: case Shader::HandleOp::Load: pc++; break;
        default: break;
        }
    }
}

/// Where in the state a texture's handle is, when it is one word there as it is (tex_desc_memo.h c2_handle_of)
uint32_t run_word(int ns, const Shader::TextureDescriptor& t, uint32_t element) {
    const uint32_t off = t.cbuf_offset + (element << t.size_shift);
    if (t.has_secondary || t.shift_single_word || (off & 7)) return RunBuf::kNoWord;
    const auto word = [&](size_t of, size_t row, uint32_t from, uint32_t n) { return off >= from && off < from + n * 8 ? (uint32_t)(of + (size_t)ns * row + (off - from)) : RunBuf::kNoWord; };
    static_assert(sizeof(NvnState::tex[0][0]) == 8 && sizeof(NvnState::samp[0][0]) == 8 && std::endian::native == std::endian::little);
    uint32_t at = word(offsetof(NvnState, samp), sizeof(NvnState::samp[0]), 0x568, 128);
    if (at == RunBuf::kNoWord) at = word(offsetof(NvnState, tex), sizeof(NvnState::tex[0]), 0x168, 128);
    return at == RunBuf::kNoWord && off < 0x120 ? word(offsetof(NvnState, tex), sizeof(NvnState::tex[0]), 0x20, 32) : at;
}

/// What a table's program reads it by
void run_table_shape(const Stage& st, const Shader::Info& in, const Shader::TextureDescriptor& t, RunShapeTable& b) {
    b.st = &st, b.tex = &t, b.ns = (uint8_t)st.nvn_stage;
    uint64_t h = 0x9E3779B97F4A7C15ull;
    const auto mix = [&](uint64_t v) { h = (h ^ v) * 0xBF58476D1CE4E5B9ull, h ^= h >> 31; };
    const auto reads = [&](uint32_t index, uint32_t offset, bool storage) -> uint32_t {   // (which one of what it is read by)
        for (uint32_t i = 0; i < b.n; i++)
            if (b.in[i].index == index && b.in[i].offset == offset && b.in[i].storage == storage) return i;
        if (b.n == RunShapeTable::kIn) return b.asked = true, ~0u;
        b.in[b.n] = {index, offset, storage};
        return b.n++;
    };
    const auto& code = in.handle_programs[t.handle_program];
    for (size_t pc = 0; pc < code.size();) {
        const auto op = static_cast<Shader::HandleOp>(code[pc++]);
        const auto word = [&] { return pc < code.size() ? code[pc++] : 0u; };
        mix((uint64_t)op);
        switch (op) {   // (their operands: EvaluateHandleProgram)
        case Shader::HandleOp::Cbuf: {
            const uint32_t index = word(), offset = word();
            mix(reads(index, offset, false));
            break;
        }
        case Shader::HandleOp::CbufDynamic: word(), b.asked = true; break;   // (at a place that is worked out)
        case Shader::HandleOp::Storage: {
            const uint32_t which = word();
            if (which >= in.storage_buffers_descriptors.size()) { b.asked = true; break; }
            const auto& d = in.storage_buffers_descriptors[which];
            mix(reads(d.cbuf_index, Shader::SimTurfStorageOrig(d), true));
            break;
        }
        case Shader::HandleOp::Immediate: case Shader::HandleOp::Tee: case Shader::HandleOp::Load: mix(word()); break;
        default: break;
        }
    }
    mix((uint64_t)view_type(t.type) << 32 | (uint64_t)t.is_depth << 31 | t.count);
    b.code = h;
}

[[gnu::noinline, gnu::cold]] RunShape* run_shape_make(const Program& p) {
    auto& store = run_shapes_store();
    store.emplace_back();
    RunShape& sh = store.back();
    sh.key = p.key, sh.variant = p.variant;
    const auto never = [&](RunWhy w) { return sh.never = w, &sh; };
    if (p.fallback || p.fallback_task || p.compute || p.key == 0x3427a1dbefd5e02cull) return never(kRunOther);   // (the last: draw()'s MaskGuard)
    // (draw()'s own by their keys: the world's lighting composite and the wheel, noted for the ultrawide menus; the web's, a pass of its own on one GPU; the noise volumes')
    for (const uint64_t k : {0x1a7482c0ec9991eaull, 0x02ff9920c2571cc2ull, 0xdc5db6b9f2ab0da3ull, 0x53509044401d78d2ull}) sh.each_pass |= p.key == k;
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
                if (!b) return never(kRunMany);
                if (c.index + k >= 3 + 16) return never(kRunOther);
                b->index = (uint8_t)(c.index + k), sh.uniforms++;
                if (b->index != 1) sh.buffers |= 1ull << (sh.n - 1);   // (c1 is the program's own words: one copy a recording)
                if (in.uses_global_memory)
                    for (const auto& d : in.storage_buffers_descriptors)
                        if (d.cbuf_index == b->index) b->offset = std::max(b->offset, Shader::SimTurfStorageOrig(d) + d.count * 16u);
            }
        for (const auto& d : in.storage_buffers_descriptors) {
            if (d.count != 1 || d.is_written || Shader::IsSimTurfStorage(d) || (d.cbuf_index == 0 && (d.cbuf_offset == 0xff0 || d.cbuf_offset >= 0x880))) return never(kRunTables);
            if (d.cbuf_index == 1 || d.cbuf_index == 2 || d.cbuf_index >= 3 + 16) return never(kRunOther);
            RunBuf* b = add(RunBuf::kStorage);
            if (!b) return never(kRunMany);
            b->index = (uint8_t)d.cbuf_index, b->offset = d.cbuf_offset, b->picked = in.native_global_bounds && d.cbuf_index != 0;
            b->c0 = tex_desc_memo::c0_ssbo_can_read(st.nvn_stage, d.cbuf_index, d.cbuf_offset);
            sh.buffers |= 1ull << (sh.n - 1), sh.storages++;
        }
        const bool fragment = st.vk_stage == VK_SHADER_STAGE_FRAGMENT_BIT;
        for (const auto& t : in.texture_descriptors) {
            if (t.handle_program != ~0u && t.count > 1) {   // (v1.4.5: a table of the lights' shadow maps)
                if (p.push || sh.tables == RunShape::kTables || t.count > RunTable::kMost || t.handle_program >= in.handle_programs.size()) return never(kRunTables);
                run_table_shape(st, in, t, sh.table[sh.tables]), sh.table[sh.tables++].before = sh.n, sh.units += t.count;
                continue;
            }
            for (uint32_t k = 0; k < t.count; k++) {
                RunBuf* b = add(RunBuf::kTexture);
                if (!b) return never(kRunMany);
                b->tex = &t, b->element = (uint8_t)k, b->c2 = tex_desc_memo::c2_can_read(st.nvn_stage, t);
                b->nothing = fragment && handle_is_storage_pointer(in, t, k);
                b->word = b->c2 ? run_word(st.nvn_stage, t, k) : RunBuf::kNoWord;
                if (!b->c2) run_read_through(in, t, *b);
                (b->c2 ? sh.c2[st.nvn_stage] : sh.from_memory) |= 1ull << (sh.n - 1);
                sh.textures |= 1ull << (sh.n - 1);
            }
        }
    }
    if (!sh.n) return never(kRunOther);
    sh.units += sh.n;
    return &sh;
}
inline RunShape* run_shape(const Program& p) {
    if (auto* f = run_shapes().find((uintptr_t)&p); f && f->second->key == p.key && f->second->variant == p.variant) [[likely]] return f->second;
    return run_shapes()[(uintptr_t)&p] = run_shape_make(p);
}

/// The handle a run's texture reads now
inline uint32_t run_handle(const NvnState& s, const RunBuf& b) {
    if (b.word != RunBuf::kNoWord) [[likely]] {
        uint32_t h;
        std::memcpy(&h, reinterpret_cast<const uint8_t*>(&s) + b.word, 4);
        return h;
    }
    return b.c2 ? tex_desc_memo::c2_handle_of(s, b.ns, *b.tex, b.element) : handle_of(s, *b.st, *b.tex, b.element);
}
/// What a handle read from memory was read through
inline void run_through(const NvnState& s, const RunBuf& b, DrawRun& r, uint32_t i) {
    RunAt& at = r.at[i];
    if (const int a = b.through[0]) at.addr = s.ubo[b.ns][a - 3].addr, at.size = s.ubo[b.ns][a - 3].size;
    if (const int a = b.through[1]) at.from = s.ubo[b.ns][a - 3].addr, at.from_size = s.ubo[b.ns][a - 3].size;
    r.banks[i] = s.ssbo_gen[b.ns];
}
/// The same, and nothing in it written since: `stands`; the stage's textures the last draw's: `bound`
inline bool run_read_same(const NvnState& s, const RunBuf& b, const DrawRun& r, uint32_t i, bool stands, bool bound) {
    if (!stands || !bound || b.asked || r.banks[i] != s.ssbo_gen[b.ns]) return false;
    const RunAt& at = r.at[i];
    const auto same = [&](int a, uint64_t addr, uint64_t size) { return !a || (s.ubo[b.ns][a - 3].addr == addr && (uint64_t)s.ubo[b.ns][a - 3].size == size); };
    return same(b.through[0], at.addr, at.size) && same(b.through[1], at.from, at.from_size);
}
/// What the game's memory is read by and the buffers' places stand by
struct RunGens {
    uint64_t stamp, updates, view, writes;
    static RunGens now() { return {lean_bind_stamp(), ub_generation(), memory_capture_view(), g_co_writes}; }
    bool operator==(const RunGens& o) const { return stamp == o.stamp && updates == o.updates && view == o.view && writes == o.writes; }
};
inline RunGens run_gens(const DrawRun& r) { return {r.stamp, r.updates, r.view, r.co_writes}; }
inline void run_gens_set(DrawRun& r, const RunGens& g) { r.stamp = g.stamp, r.updates = g.updates, r.view = g.view, r.co_writes = g.writes; }

/// The tables met, and what they were found by last
struct RunTables {
    static constexpr size_t kMost = 32;
    std::vector<std::unique_ptr<RunTable>> all;
    struct Asked {
        uint64_t code = 0, at[RunShapeTable::kIn][2] = {};
        RunGens gens{~0ull, 0, 0, 0};
        RunTable* is = nullptr;
    } asked[16];
    uint64_t turn = 0;
    uint32_t versions = 0;
};
TLS_OBJECT(run_tables, RunTables)
/// The table that a program's draw reads now, by what its program says of its elements (stage_handles, which the whole way asks). While nothing of the game's memory was written
/// that programs read, and it is read by the same words and buffers, it is the one it was. gens: what stands now; standing: such answers may be kept (not in the frame's tail)
RunTable* run_table_now(const NvnState& s, const RunShapeTable& t, uint64_t key, const RunGens& gens, bool standing) {
    RunTables& all = run_tables();
    run_st.tables++;
    uint64_t at[RunShapeTable::kIn][2] = {};
    RunTables::Asked* known = nullptr;
    if (standing && !t.asked) {
        for (uint32_t i = 0; i < t.n; i++) {
            const uint32_t index = t.in[i].index, offset = t.in[i].offset;
            if (!t.in[i].storage) at[i][0] = stage_cbuf_word(s, *t.st, index, offset);
            else if (tex_desc_memo::c0_ssbo_can_read(t.ns, index, offset)) tex_desc_memo::c0_ssbo_read(s, t.ns, offset, &at[i][0], &at[i][1]);
            else at[i][0] = stage_cbuf_word(s, *t.st, index, offset) | (uint64_t)stage_cbuf_word(s, *t.st, index, offset + 4) << 32, at[i][1] = stage_cbuf_word(s, *t.st, index, offset + 8);
        }
        known = &all.asked[t.code >> 60];
        if (known->is && known->code == t.code && known->gens == gens && !std::memcmp(known->at, at, sizeof at)) return known->is->turn = ++all.turn, known->is;
    }
    run_st.tables_asked++;
    uint32_t h[RunTable::kMost];
    const uint32_t count = t.tex->count;
    stage_handles(s, *t.st, t.tex->handle_program, count, h, key);
    const uint32_t first = h[0] ? h[0] : stage_handle(s, *t.st, t.tex->handle_program, 0);
    const VkImageViewType type = view_type(t.tex->type);
    RunTable* is = nullptr;
    for (const auto& o : all.all)
        if (o->first == first && o->count == count && o->type == type && o->depth == t.tex->is_depth && !std::memcmp(o->handle, h, count * 4)) { is = o.get(); break; }
    if (!is) {   // (the one asked for longest ago gives place)
        if (all.all.size() < RunTables::kMost) all.all.push_back(std::make_unique<RunTable>()), is = all.all.back().get();
        else {
            is = std::min_element(all.all.begin(), all.all.end(), [](const auto& a, const auto& b) { return a->turn < b->turn; })->get();
            for (RunTables::Asked& a : all.asked)
                if (a.is == is) a.is = nullptr;
        }
        std::memcpy(is->handle, h, count * 4);
        is->first = first, is->count = count, is->type = type, is->depth = t.tex->is_depth, is->pass = -1, is->version = ++all.versions;
    }
    if (known) known->code = t.code, known->gens = gens, known->is = is, std::memcpy(known->at, at, sizeof at);
    is->turn = ++all.turn;
    return is;
}
/// Whether a table's textures can be read in the open pass as they are, each looked up as build_descriptors looks a table's up: once a pass, and once a submission.
/// false: only the whole way will do (one brought up to date took another's place, or ended the pass; or one that has to be made ready first)
[[gnu::noinline]] bool run_table_lookup(VkCommandBuffer cmd, RunTable& t, int64_t pass_now) {
    run_st.tables_ready++;
    t.pass = -1;   // (until it is whole)
    const uint64_t registered = registrations_generation(), samplers = sampler_registrations_generation(), gone = texture_destroy_generation();
    const uint32_t epoch = texture_epoch();
    alignas(32) uint8_t now[RunTable::kMost * 24];
    VkDescriptorImageInfo img{};
    for (uint32_t k = 0; k < t.count; k++) {
        const uint32_t handle = t.handle[k];
        if (!k || handle != t.handle[k - 1]) {   // (unused ones are 0, one after another)
            Texture* tex = nullptr;
            upload_defer_ok = true;   // (a draw's: its new ASTC textures may wait a frame)
            VkImageView view = handle ? texture_view_of(handle, t.type, ViewUse::Sample, VK_FORMAT_UNDEFINED, &tex) : VK_NULL_HANDLE;
            upload_defer_ok = false;
            if (view && tex && t.depth && !is_depth_format(tex->format)) view = VK_NULL_HANDLE, tex = nullptr;
            const bool depth_image = view && is_depth_texture(tex);
            if (view && tex) {
                if (run_target_bits(tex) || depth_twin_pending(tex)) return false;
                if (tex->gpu_written && temporal_scene_waits(tex)) return false;
                if (depth_image) {
                    if (tex->layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL) return false;
                    texture_transition_layout(cmd, tex, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);   // (it is in it: noted, as draw() does)
                }
            }
            const VkSampler sampler = sampler_for((int)(handle >> 20), t.depth, tex && tex->levels <= 1);
            img = {sampler, view ? view : dummies.view[(int)t.type], depth_image ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_GENERAL};
            if (draw_overhead_lean::image_unbindable(img, dev.null_descriptor)) return false;
        }
        std::memcpy(now + k * 24, &img, 20), std::memset(now + k * 24 + 20, 0, 4);
    }
    if (registrations_generation() != registered || texture_destroy_generation() != gone || sampler_registrations_generation() != samplers) return false;
    if (std::memcmp(now, t.packed, t.count * 24)) std::memcpy(t.packed, now, t.count * 24), t.version = ++run_tables().versions;
    t.registered = registered, t.destroyed = gone, t.samplers = samplers, t.epoch = epoch, t.pass = pass_now;
    return true;
}
inline bool run_table_ready(VkCommandBuffer cmd, RunTable& t, int64_t pass_now) {
    if (t.pass == pass_now && t.epoch == texture_epoch() && t.registered == registrations_generation() && t.destroyed == texture_destroy_generation() && t.samplers == sampler_registrations_generation())
        [[likely]] return true;
    return run_table_lookup(cmd, t, pass_now);
}
/// The next draw's tables. 0: the ones sent last, 1: another, -1: only the whole way will do (why)
int run_draw_tables(VkCommandBuffer cmd, const NvnState& s, DrawRun& r, int64_t pass_now, const RunGens& gens, RunWhy& why) {
    int changed = 0;
    for (uint32_t j = 0; j < r.shape->tables; j++) {
        RunTable* const t = run_table_now(s, r.shape->table[j], r.p->key, gens, !g_co_tail);
        if (!run_table_ready(cmd, *t, pass_now)) return why = kRunPlace, -1;
        if (t == r.table[j] && t->version == r.table_version[j]) continue;
        if (t->first != r.table_first[j] && !run_holds(s, r, registrations_generation())) return why = kRunAnswer, -1;
        r.table[j] = t, r.table_version[j] = t->version, r.table_first[j] = t->first, changed = 1;
    }
    return changed;
}
/// A way's descriptors as its program's template takes them: its own, and its tables' between them
const uint8_t* run_units(const DrawRun& r, uint8_t* space) {
    const RunShape& sh = *r.shape;
    if (!sh.tables) [[likely]] return r.packed;
    uint8_t* to = space;
    uint32_t i = 0;
    const auto put = [&](const uint8_t* from, uint32_t n) { std::memcpy(to, from, n * 24), to += n * 24; };
    for (uint32_t j = 0; j < sh.tables; j++) {
        put(r.packed + i * 24, sh.table[j].before - i), i = sh.table[j].before;
        put(r.table[j]->packed, sh.table[j].tex->count);
    }
    put(r.packed + i * 24, sh.n - i);
    return space;
}

/// The next draw's textures, over the ones kept. 0: the same ones, 1: some changed, -1: one that only the whole way can bind (why)
/// (what is kept is right for the handles kept with it all the same)
int run_textures(VkCommandBuffer cmd, const NvnState& s, const DrawArgs& d, DrawRun& r, bool stands, RunWhy& why) {
    SlotAnswers& known = slot_answers();
    if (known.reg != r.registered) known.reg = r.registered, std::memset(known.fast, SlotAnswers::kUnknown, sizeof known.fast);
    tex_desc_memo::State& memo = tex_desc_memo_tls();
    const RunShape& sh = *r.shape;
    uint64_t destroyed = r.destroyed, look = sh.from_memory;
    for (int ns = 0; ns < 5; ns++)   // (a stage's own bindings, where the game's are not the last draw's)
        if (sh.c2[ns] && s.tex_gen[ns] != r.tex_gen[ns]) look |= sh.c2[ns];
    int changed = 0;
    bool asked = false;                        // (the program holds for all that is bound now)
    const bool defer = !character_draw(s, d);   // (v1.3.1: a character's textures are never put off, and are kept beside the others': looked for as the whole way does)
    for (uint64_t left = look; left; left &= left - 1) {
        const uint32_t i = (uint32_t)__builtin_ctzll(left);
        const RunBuf& b = sh.buf[i];
        if (!b.c2) {
            if (run_read_same(s, b, r, i, stands, s.tex_gen[b.ns] == r.tex_gen[b.ns])) {
                run_st.unread++;
                continue;
            }
            run_st.read++;
        }
        const uint32_t h = run_handle(s, b);
        const uint32_t was = r.handle[i];
        if (h == was) {
            if (!b.c2) run_through(s, b, r, i);
            continue;
        }
        if (!asked && (!h || !was || run_answer(known, h) != run_answer(known, was)) && !(asked = run_holds(s, r, r.registered))) return why = kRunAnswer, -1;
        if (b.nothing) {   // (nothing is bound for it, but the program's variant was picked by what it says)
            r.handle[i] = h;
            if (!b.c2) run_through(s, b, r, i);
            continue;
        }
        if (!(r.movable >> i & 1)) return why = kRunPlace, -1;
        const VkImageViewType vt = view_type(b.tex->type);
        tex_desc_memo::HitResult hr;
        const auto touch = [&](tex_desc_memo::State& st, tex_desc_memo::Entry& e, uint32_t epoch, bool defer) { tex_desc_touch_slow(st, e, epoch, defer, &destroyed); };
        if (!tex_desc_memo::lookup(memo, h, vt, b.tex->is_depth, defer, r.epoch, destroyed, tex_desc_exact_stale, dummies.view[(int)vt], hr, texture_still_resolved, tex_desc_zero_sampler,
                                   touch, texture_slot_version) || hr.nonzero_dummy)   // (or one with no image yet: a stand-in)
            return why = kRunTexture, -1;
        uint16_t targets = 0;
        if (!run_readable(hr, targets) || targets) return why = kRunPlace, -1;
        if (hr.depth_tex) texture_transition_layout(cmd, hr.depth_tex, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);   // (it is in it: noted, as draw() does)
        static_assert(offsetof(VkDescriptorImageInfo, imageLayout) == 16);
        std::memcpy(r.packed + i * 24, &hr.img, 20);
        r.handle[i] = h, changed = 1;
        if (!b.c2) run_through(s, b, r, i);
    }
    if (changed && (registrations_generation() != r.registered || texture_destroy_generation() != r.destroyed || sampler_registrations_generation() != r.samplers))
        return why = kRunTexture, -1;   // (a texture brought up to date took another one's place)
    std::memcpy(r.tex_gen, s.tex_gen, sizeof r.tex_gen);
    return changed;
}
/// Its buffers the same way. asked: what stood when its textures were asked for
int run_buffers(const NvnState& s, DrawRun& r, const RunGens& asked) {
    const RunGens now_at = RunGens::now();
    const bool stands = now_at == run_gens(r);
    const uint64_t salign = storage_binding_align();
    int changed = 0;
    uint64_t fresh = 0;
    for (uint64_t left = r.shape->buffers; left; left &= left - 1) {
        const uint32_t i = (uint32_t)__builtin_ctzll(left);
        const uint64_t bit = left & -left;
        const RunBuf& b = r.shape->buf[i];
        RunAt& at = r.at[i];
        VkDescriptorBufferInfo now;
        if (b.kind == RunBuf::kStorage) {   // (as build_descriptors has a plain one, only read)
            const uint64_t from = b.index ? s.ubo[b.ns][b.index - 3].addr : s.ssbo_gen[b.ns], from_size = b.index ? s.ubo[b.ns][b.index - 3].size : 0;
            if (stands && (r.placed & bit) && from == at.from && from_size == at.from_size) {
                if (r.noted & bit) memory_co_in_place(kCoRead, at.addr);
                continue;
            }
            const uint64_t noted = memory_co_in_place_n();
            uint64_t addr, size;
            if (b.c0) {
                tex_desc_memo::c0_ssbo_read(s, b.ns, b.offset, &addr, &size);
            } else {
                addr = stage_cbuf_word(s, *b.st, b.index, b.offset) | (uint64_t)stage_cbuf_word(s, *b.st, b.index, b.offset + 4) << 32;
                size = stage_cbuf_word(s, *b.st, b.index, b.offset + 8);
            }
            at.from = from, at.from_size = from_size, r.placed |= bit, at.addr = addr, fresh |= bit;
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
                BufferRef q{};
                if (base < (1ull << 40)) {   // (else a virtual pool's: gp_table_cover)
                    if (bare) {
                        q = gpu_buffer_bind(base, n, false);
                        if (q) memory_co_in_place(kCoBare, r.p->key);
                    } else {
                        q = fast_read_bind(base, n);
                    }
                }
                if (!q) return r.placed &= ~bit, -1;
                now = {q.buffer, q.offset, n};
            }
            r.noted = memory_co_in_place_n() != noted ? r.noted | bit : r.noted & ~bit;
        } else {
            if (b.index >= 3) {
                const nvn_p_bind_buf& u = s.ubo[b.ns][b.index - 3];
                if (stands && (r.placed & bit) && u.addr == at.addr && (uint64_t)u.size == at.size) {
                    if (r.noted & bit) memory_co_in_place(kCoRead, at.addr);
                    continue;
                }
                at.addr = u.addr, at.size = u.size, r.placed |= bit;
            }
            fresh |= bit;
            const uint64_t noted = memory_co_in_place_n();
            if (!uniform_quick(s, *b.st, b.index, &now, b.offset)) now = uniform_range(s, *b.st, b.index);
            r.noted = memory_co_in_place_n() != noted ? r.noted | bit : r.noted & ~bit;
        }
        if (std::memcmp(r.packed + i * 24, &now, 24)) std::memcpy(r.packed + i * 24, &now, 24), changed = 1;
    }
    const RunGens after = RunGens::now();
    run_gens_set(r, after == now_at && after == asked ? after : RunGens{~0ull, 0, 0, 0});
    r.fresh = fresh;
    return changed;
}
/// Its vertex streams, over the ones bound (vb): the streams that changed, [lo, hi). As draw() binds them. was: the stamp the ones kept were bound at
void run_vertices(const NvnState& s, RunBook& bk, uint64_t was, LastVb& vb, uint32_t& lo, uint32_t& hi) {
    const uint64_t stamp = lean_bind_stamp();
    lo = 16, hi = 0;
    const bool stands = stamp == was && bk.complete;
    bool complete = true, strides = true;
    for (uint32_t b = 0; b < 16; b++) strides &= (uint32_t)s.vstream[b].stride == bk.strides[b];
    if (stands && strides && !std::memcmp(bk.vbuf, s.vbuf, sizeof bk.vbuf)) return void(bk.vb_stamp = stamp);
    for (uint32_t b = 0; b < 16; b++) {
        const NVNbufferRange& v = s.vbuf[b];
        if (stands && v.address == bk.vbuf[b].address && v.size == bk.vbuf[b].size && (uint32_t)s.vstream[b].stride == bk.strides[b]) continue;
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
        bk.strides[b] = (uint32_t)s.vstream[b].stride;
        if (vb.b[b] == buffer && vb.o[b] == o && vb.z[b] == z && vb.s[b] == stride) continue;
        vb.b[b] = buffer, vb.o[b] = o, vb.z[b] = z, vb.s[b] = stride;
        lo = std::min(lo, b), hi = b + 1;
    }
    std::memcpy(bk.vbuf, s.vbuf, sizeof bk.vbuf);
    bk.complete = complete, bk.vb_stamp = lean_bind_stamp() == stamp ? stamp : ~0ull;
}

/// What the short way would have bound for a draw that goes the whole way; compared when that is done
struct RunCheck {
    bool armed = false;
    bool moved, indexed, restated, jump, opens;   // (moved: textures of its own; restated, jump: its dynamic state and constants are set by one function both ways; opens: its pass's first)
    VkImageLayout layout;                  // (opens: how the depth is held)
    RunKind kind, of;                      // (what it is counted as, and what its way is)
    uint16_t writes, samples;
    uint32_t n;
    int draws;
    int64_t which_pass;
    uint64_t textures, whole_n;
    const Program* p;
    const PipeEntry* entry;
    BufferRef ib;
    uint64_t ib_bytes;
    VkIndexType itype;
    alignas(32) uint8_t packed[RunShape::kMost * 24];
    uint8_t push[kPushSize];
    LastVb vb;
    DynState dyn;
    const RunShape* shape;
    const NvnState* state;
    RunGens gens;                          // (v1.4.6: what all of this stood by as it was worked out; the buffers asked for anew for it; the game's indices)
    uint64_t fresh, ibuf;
    alignas(32) uint8_t table[RunShape::kTables][RunTable::kMost * 24];   // (its tables)
    RunCheck() {}   // (nothing else: it is made for every draw)
    void compare() const;
    ~RunCheck() { if (armed) [[unlikely]] compare(); }
};
/// The bytes [at, at + n) of one of the recording's streams: the one in use, or (v1.3.3) one it outgrew, whose copies stand until its end. null: not a stream's
const uint8_t* run_stream_bytes(VkBuffer b, VkDeviceSize at, VkDeviceSize n) {
    if (!cur || !b || n == VK_WHOLE_SIZE) return nullptr;
    if (b == cur->stream) return at + n <= cur->used ? static_cast<const uint8_t*>(cur->mapped) + at : nullptr;
    for (size_t i = 0; i < cur->si && i < cur->streams.size(); i++)
        if (const auto& s = cur->streams[i]; s.buffer == b) return at + n <= s.size ? static_cast<const uint8_t*>(s.mapped) + at : nullptr;
    return nullptr;
}
/// Where a buffer's bytes lie for the GPU
uint64_t run_address(VkBuffer b) {
    VkBufferDeviceAddressInfo info{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
    info.buffer = b;
    return b ? vkGetBufferDeviceAddress(dev.device, &info) : 0;
}
/// Two bound ranges the same: the same place, or two copies in the recording's streams with the same bytes (one is made anew each time it is asked for); or (v1.4.6) one place of
/// the game's memory by way of two buffers that lie over it (it was bound again as another in between)
bool run_same_range(VkBuffer a, VkDeviceSize ao, VkDeviceSize az, VkBuffer b, VkDeviceSize bo, VkDeviceSize bz) {
    if (az != bz) return false;
    if (a == b && ao == bo) return true;
    const uint8_t* const x = run_stream_bytes(a, ao, az);
    const uint8_t* const y = run_stream_bytes(b, bo, bz);
    if (x || y) return x && y && !std::memcmp(x, y, az);
    const uint64_t at = a != b && a && b ? run_address(a) : 0;
    return at && at + ao == run_address(b) + bo;
}
/// Where a range lies, for the line that says two differ
const char* run_where(VkBuffer b, VkDeviceSize at, VkDeviceSize n, char (&out)[96]) {
    const char* const in = !b ? "nothing" : cur && b == cur->stream ? "the recording's copy" : run_stream_bytes(b, at, 0) ? "a copy in a stream it outgrew" : "the game's memory";
    snprintf(out, sizeof out, "%s at %#llx (%lld bytes)", in, (unsigned long long)at, n == VK_WHOLE_SIZE ? -1ll : (long long)n);
    return out;
}
/// The descriptors the whole way has just bound, as the program's template takes them; null: not known
const uint8_t* run_whole_packed(const Program& p, uint32_t n, uint8_t* space) {
    if (p.push) {
        const Pushed& pd = pushed()[0];
        return pd.layout == p.layout && pd.packed_n == n * 24 ? pd.packed : nullptr;
    }
    const DescTemplate* const dt = desc_template_for(p);
    const DescWriter& wr = dw();
    uint16_t at[RunShape::kMost + RunShape::kTables + 1];
    if (!dt || !dt->set_tpl || dt->data_bytes != n * 24 || wr.prog != &p || wr.writes.size() > RunShape::kMost + RunShape::kTables || pack_writes(wr, *dt, space, at) != n * 24) return nullptr;
    return space;
}
/// (v1.4.6) A buffer of a draw asked for from nothing, by the short way's own code. false: it is not to be had, or not one that is asked for
[[gnu::noinline, gnu::cold]] bool run_ask_buffer(const NvnState& s, const Program& p, const RunShape& sh, uint32_t i, VkDescriptorBufferInfo& out) {
    if (!(sh.buffers >> i & 1)) return false;
    const auto r = std::make_unique<DrawRun>();
    r->p = const_cast<Program*>(&p), r->shape = const_cast<RunShape*>(&sh), r->n = sh.n;
    run_gens_set(*r, RunGens{~0ull, 0, 0, 0});
    const bool ok = run_buffers(s, *r, RunGens::now()) >= 0;
    std::memcpy(&out, r->packed + i * 24, 24);
    return ok;
}
[[gnu::noinline, gnu::cold]] void RunCheck::compare() const {
    const char *what = nullptr, *how = "";
    const RunBook& bk = run_book();
    if (bk.whole_n == whole_n) return;   // (it was left out: its pipeline was not ready, say)
    if (bk.last != p) {   // (another variant of the program is ready since: that says nothing. Not so when its textures chose it)
        if (!moved) return;
        what = "its program";
    }
    const Pass& ps = pass();
    const CmdBound& cb = bound();
    alignas(32) uint8_t space[RunShape::kUnits * 24];
    const uint8_t* const whole = what ? nullptr : run_whole_packed(*p, shape->units, space);
    uint32_t at = 0;
    char where[2][96] = {"", ""};
    // (v1.4.6: the two ways look one after the other, and the game may write, or its memory be bound again, in between: such a one says nothing of either)
    const bool still = RunGens::now() == gens;
    bool between = false;
    const VkBuffer whole_ib = (VkBuffer)(uintptr_t)cb.ib.buffer;
    if (what) {
    } else if (!ps.open || (!opens && (st_passes != which_pass || ps.draws != draws + 1))) what = "its pass";
    else if (opens && cached_targets.depth && ps.depth_layout != layout) what = "how its depth is held";
    else if (bk.whole_entry != entry) what = "its pipeline";
    else if (bk.whole_writes != writes || bk.whole_samples != samples) what = "what it does to its targets";
    else if (!cb.dyn_valid || (!restated && !jump && std::memcmp(&cb.dyn, &dyn, sizeof dyn))) what = "its dynamic state";
    else if (!jump && p->uses_push && (!cb.push_valid || std::memcmp(cb.push_data, push, sizeof push))) what = "its push constants";
    else if (!whole) what = "how many descriptors it has";
    else if (indexed && cb.ib.type != (uint32_t)itype) what = "its indices' type";
    else if (indexed && whole_ib != ib.buffer && !(run_stream_bytes(whole_ib, 0, 0) && run_stream_bytes(ib.buffer, 0, 0))) {
        const BufferRef now = geometry_bind(ibuf, ib_bytes);
        if (!now || now.buffer != whole_ib || !run_same_range(now.buffer, now.offset, ib_bytes, ib.buffer, ib.offset, ib_bytes)) {
            if (still) what = "its indices", run_where(ib.buffer, ib.offset, ib_bytes, where[0]), run_where(whole_ib, 0, 0, where[1]);
            else between = true;
        }
    }
    for (uint32_t j = 0; j < shape->tables && !what; j++)
        for (uint32_t k = 0, from = shape->table[j].before + (j ? shape->table[0].tex->count : 0); k < shape->table[j].tex->count && !what; k++)
            if (std::memcmp(table[j] + k * 24, whole + (from + k) * 24, 20)) what = "a table's texture", at = k;
    for (uint32_t i = 0; i < n && !what; i++) {
        const uint32_t u = shape->unit(i);
        if (textures >> i & 1) {   // (a sampler, a view, a layout, and four bytes of nothing)
            if (std::memcmp(packed + i * 24, whole + u * 24, 20)) what = "a texture", at = i;
            continue;
        }
        VkDescriptorBufferInfo a, b, c{};
        std::memcpy(&a, packed + i * 24, 24), std::memcpy(&b, whole + u * 24, 24);
        if (run_same_range(a.buffer, a.offset, a.range, b.buffer, b.offset, b.range)) continue;
        // (asked for a third time: what the whole way has now, and the short way asked for anew too or something moved: it was written in between. Kept from a draw before
        // while nothing had moved: that is the short way's own mistake)
        const bool asked = run_ask_buffer(*state, *p, *shape, i, c);
        const bool as_short = asked && run_same_range(c.buffer, c.offset, c.range, a.buffer, a.offset, a.range);
        const bool as_whole = asked && run_same_range(c.buffer, c.offset, c.range, b.buffer, b.offset, b.range);
        if (asked && !as_short && (!as_whole || fresh >> i & 1 || !still)) {
            between = true;
            continue;
        }
        what = "a buffer", at = i, how = as_whole ? ", kept from a draw before it," : asked ? ", and so again asked anew," : "";
        run_where(a.buffer, a.offset, a.range, where[0]), run_where(b.buffer, b.offset, b.range, where[1]);
    }
    for (uint32_t i = 0; i < 16 && !what; i++)
        if (vb.s[i] != cb.vb.s[i] || !run_same_range(vb.b[i], vb.o[i], vb.z[i], cb.vb.b[i], cb.vb.o[i], cb.vb.z[i])) {
            if (still || vb.s[i] != cb.vb.s[i]) what = "a vertex stream", at = i;
            else between = true;
        }
    run_st.checked[kind]++, run_st.all_checked[kind]++;
    if (!what) {
        if (between) return void(run_st.between++);
        if (const int64_t k = ++run_st.all_equal[kind]; k == 5000) run_st.one_in[kind] = 255;
        else if (k == 20000) run_st.one_in[kind] = 1023;
        else if (k == 200000) run_st.one_in[kind] = 4095;
        return;
    }
    // (v1.4.6: a kind is off for the third among 1,000, a program for the third where one in 500 of its own differed. It was the third of a session, of whatever kind of program: v1.4.5's
    // first long one came to it after 40,252 equal ones, for one program's pointer, and 1,400 draws a frame of Kokiri Forest went the whole way from there on)
    int64_t(&when)[2] = run_st.differ_at[kind];
    run_st.broken[kind] = run_st.differ[kind] >= 2 && run_st.all_checked[kind] - when[0] < 1000;
    when[0] = when[1], when[1] = run_st.all_checked[kind], run_st.differ[kind]++;
    RunShape& own = *const_cast<RunShape*>(shape);
    if (++own.differ >= 3 && own.differ * 500 > own.checks) own.never = kRunDiffered;
    char word[160] = "";
    if (what && at < n && !std::strcmp(what, "a buffer") && shape->buf[at].kind == RunBuf::kStorage && shape->buf[at].index >= 3) {   // (where its pointer lies: written since it was handed over?)
        const RunBuf& b = shape->buf[at];
        const uint64_t lies = state->ubo[b.ns][b.index - 3].addr + b.offset;
        uint32_t live = 0;
        if (host->gpu_read(lies, &live, 4)) snprintf(word, sizeof word, "; its pointer lies at %#llx, %#x as it was handed over, %#x there now", (unsigned long long)lies, stage_cbuf_word(*state, *b.st, b.index, b.offset), live);
    }
    logf("vk: draws in a row: after %lld equal ones, a draw of program %016llx%s%s%s%s would have differed the short way in %s (%u of %u)%s%s%s%s%s%s%s", (long long)run_st.all_equal[kind],
         (unsigned long long)p->key, moved ? " with textures of its own" : "", restated ? " in another state" : "", jump ? " back to a way kept" : "",
         of == kRunSets ? " with a set" : of == kRunReads ? " that reads a target" : "", what, at, n, how,
         where[0][0] ? ": " : "", where[0], where[0][0] ? ", the whole way " : "", where[1],
         word, run_st.broken[kind] ? ": the third of late; every draw of its kind goes the whole way from here on" : own.never == kRunDiffered ? ": the third of this program; its draws go the whole way from here on" : "");
}

/// Whether two states blend and mask the colours there are alike. (v1.4.6: what is set of those there are not is what a pass with more of them left behind, another at every turn: the
/// depth prepass and the shadows have none, and each of their draws met in a dozen such states was a dozen ways)
inline bool run_state_colours(const uint8_t* now, const DrawRun& r, int colours) {
    constexpr size_t kColour = offsetof(NvnState, color) - DrawRun::kAt1, kMask = offsetof(NvnState, chmask) - DrawRun::kAt1;
    nvn_color_st a, b;
    nvn_chmask_st m, n;
    std::memcpy(&a, now + offsetof(NvnState, color), sizeof a), std::memcpy(&b, r.state1 + kColour, sizeof b);
    std::memcpy(&m, now + offsetof(NvnState, chmask), sizeof m), std::memcpy(&n, r.state1 + kMask, sizeof n);
    return !(((uint32_t)a.blend_en ^ (uint32_t)b.blend_en) & ((1u << colours) - 1)) && a.logic_op == b.logic_op && a.alpha_func == b.alpha_func &&
           !((m.mask ^ n.mask) & (uint32_t)((1ull << 4 * colours) - 1)) && !std::memcmp(now + offsetof(NvnState, blend), r.state1, (size_t)colours * sizeof(nvn_blend_st));
}
/// Whether what may not be another in a state is the same (how polygons are drawn and the vertices' strides may; viewport, scissor, depth range and bias, stencil words, blend colour;
/// and the colours past the pass's)
inline bool run_state_near(const uint8_t* now, const DrawRun& r, int colours) {
    constexpr size_t kMs = offsetof(NvnState, ms), kPoly = offsetof(NvnState, poly), kDepth = offsetof(NvnState, ds), kStreams = offsetof(NvnState, vstream), kRest = offsetof(NvnState, restart);
    static_assert(DrawRun::kAt1 == offsetof(NvnState, blend) && offsetof(NvnState, color) < offsetof(NvnState, chmask) && offsetof(NvnState, chmask) < kMs && kMs < kPoly && kPoly < kDepth &&
                  kDepth < kStreams && kStreams < DrawRun::kTo1 && DrawRun::kAt2 < kRest && kRest < DrawRun::kTo2);
    return !std::memcmp(now + kDepth, r.state1 + (kDepth - DrawRun::kAt1), kStreams - kDepth) && !std::memcmp(now + kMs, r.state1 + (kMs - DrawRun::kAt1), kPoly - kMs) &&
           !std::memcmp(now + kRest, r.state2 + (kRest - DrawRun::kAt2), DrawRun::kTo2 - kRest) && run_state_colours(now, r, colours);
}
inline bool run_state_same(const uint8_t* now, const DrawRun& r) {
    return !std::memcmp(now + DrawRun::kAt1, r.state1, sizeof r.state1) && !std::memcmp(now + DrawRun::kAt2, r.state2, sizeof r.state2);
}
/// What a program's translation goes by of its targets (graphics_program: how each colour's numbers are read, how many there are, whether there is a depth)
inline uint64_t run_targets_sort(const Targets& at) {
    uint8_t types[8];
    color_types_of(at, types);
    uint64_t h;
    std::memcpy(&h, types, 8);
    return ((h ^ (uint64_t)at.n << 1 ^ (at.depth != nullptr)) + 0x9E3779B97F4A7C15ull) * 0xBF58476D1CE4E5B9ull;
}
/// The way kept for the bound program and this state; one in a state near it where there is none (near: only looked for). Of two alike, the one drawn into targets of this sort:
/// (v1.4.6) the other may be another translation of the program, and each took the other's place in turn, a whole draw every time. of: that translation's own alone
/// is: the state's own number (run_state_hash). (v1.4.9) By their numbers first: a way in another state is not looked at, unless none is in this one
DrawRun* run_find(const RunBook& bk, const NvnState& s, int prim, uint64_t is, bool& near, const Program* of = nullptr) {
    DrawRun *other = nullptr, *alike = nullptr;
    near = false;
    const int first = bk.first(s.prog.serial);
    for (int i = first; i >= 0; i = bk.next_of[i]) {
        if (bk.state_of[i] != is || bk.serial_of[i] != s.prog.serial || bk.prim_of[i] != prim) continue;
        DrawRun* const r = bk.ways[(size_t)i].get();
        if (of && r->p != of) continue;
        if (of || bk.sort_of[i] == bk.sort) return r;
        if (!alike) alike = r;
    }
    if (alike) return alike;
    const uint8_t* const now = reinterpret_cast<const uint8_t*>(&s);
    for (int i = first; i >= 0; i = bk.next_of[i]) {
        if (bk.serial_of[i] != s.prog.serial || bk.prim_of[i] != prim) continue;
        DrawRun* const r = bk.ways[(size_t)i].get();
        if ((of && r->p != of) || !run_state_near(now, *r, cached_targets.n) || std::memcmp(&s.prog, &r->prog, sizeof r->prog)) continue;
        if (!other || r->pass == bk.pass) other = r;   // (one of this pass before one that is to be renewed)
    }
    return near = other != nullptr, other;
}
/// What is new of a draw there is no way for (the log's: which of a state's parts is another at each draw)
const char* const kRunNew[8] = {"programs with none", "programs' words", "blending or colour masks", "depth or stencil", "vertex inputs", "the rest of the state", "what a way may change", "another translation"};
[[gnu::noinline]] int run_new_for(const RunBook& bk, const NvnState& s, int prim, const Program* p) {
    const uint8_t* const now = reinterpret_cast<const uint8_t*>(&s);
    int most = 0;
    for (int i = bk.first(s.prog.serial); i >= 0; i = bk.next_of[i]) {
        if (bk.prim_of[i] != prim || bk.serial_of[i] != s.prog.serial) continue;
        const DrawRun& r = *bk.ways[(size_t)i];
        const auto same = [&](size_t from, size_t to) { return !std::memcmp(now + from, r.state1 + (from - DrawRun::kAt1), to - from); };
        const int what = std::memcmp(&s.prog, &r.prog, sizeof r.prog) ? 1 : !run_state_colours(now, r, cached_targets.n) || !same(offsetof(NvnState, ms), offsetof(NvnState, poly)) ? 2 : !same(offsetof(NvnState, ds), offsetof(NvnState, vattr)) ? 3
                       : !same(offsetof(NvnState, vattr), offsetof(NvnState, vstream)) ? 4 : !run_state_near(now, r, cached_targets.n) ? 5 : !run_state_same(now, r) ? 6 : 7;
        most = std::max(most, what);   // (the nearest)
    }
    return most;
}
/// The pipeline of a way's next draw in a state near its last one's; null: only the whole way will do
PipeEntry* run_restate(const NvnState& s, DrawRun& r) {
    uint8_t types[8];
    color_types_of(cached_targets, types);
    PipeEntry* const pe = graphics_pipeline(*r.p, s, cached_targets, r.topo, types);
    if (!pe->ready.load(std::memory_order_acquire) || !pe->pipeline.load(std::memory_order_acquire)) return nullptr;
    return pe;
}
/// A way's descriptors, all of them, to the command buffer. false: no set to be had
bool run_send(VkCommandBuffer cmd, const DrawRun& r, Pushed& pd) {
    const Program& p = *r.p;
    if (p.push) {
        std::memcpy(pd.packed, r.packed, r.n * 24);
        pd.cmd = cmd, pd.layout = p.layout, pd.packed_n = r.n * 24, pd.packed_writes = 0, pd.n = SIZE_MAX;
        push_packed_send(cmd, r.tpl, pd);
        return true;
    }
    const VkDescriptorSet set = pool_set_take(p);
    pd.cmd = VK_NULL_HANDLE;   // (what was pushed is not known to stay)
    if (!set) return false;
    const RunShape& sh = *r.shape;
    cur->pool_sets++, cur->pool_descs[0] += sh.uniforms, cur->pool_descs[1] += sh.storages, cur->pool_descs[2] += sh.units - sh.uniforms - sh.storages;
    alignas(32) uint8_t space[RunShape::kUnits * 24];   // (not cleared: for a program with tables alone)
    pool_set_send(cmd, p, set, r.tpl, run_units(r, space), sh.units * 24);
    pd.set_cmd = cmd, pd.set_layout = p.layout;
    return true;
}
/// Whether a way's next draw finds bound what its last one left
inline bool run_bound(const DrawRun& r, VkCommandBuffer cmd, const CmdBound& cb, const Pushed& pd) {
    const Program& p = *r.p;
    if (cb.pipeline != r.pipeline || (p.uses_push && !(cb.push_valid && cb.push_layout == p.layout && cb.push_stages == p.push_stages))) return false;
    return p.push ? pd.cmd == cmd && pd.layout == p.layout && pd.packed_n == r.n * 24 : pd.set_cmd == cmd && pd.set_layout == p.layout;
}
/// Whether a draw of a way asks the pass for more than going on (draw_hazards): it reads what another wrote there, or writes what another read
inline bool run_hazard(const DrawRun& r, const Pass& ps) { return (r.samples & ps.written & ~r.writes) || (r.writes & ps.sampled_targets); }
/// What kind of draw a program's is. samples: which of its targets it reads
inline RunKind run_kind(const Program& p, const RunShape& sh, uint16_t samples, int colours) {
    return sh.tables ? kRunTabled : !p.push ? kRunSets : samples ? kRunReads : sh.follows ? kRunFollow : colours != 0 ? kRunColour : kRunDepth;
}
inline bool run_kind_on(RunKind kind, const RunShape& sh, uint16_t samples) {
    return runs_on(kind) && (!samples || runs_on(kRunReads)) && (!sh.follows || runs_on(kRunFollow));
}
/// Whether some texture of its has no handle: any translation is right for that one, and the whole way may have another
inline bool run_empty(const DrawRun& r) {
    for (uint64_t left = r.shape->textures; left; left &= left - 1)
        if (!r.handle[__builtin_ctzll(left)]) return true;
    return false;
}

/// Whether a way is right as it is for the pass that is open
inline bool run_right(const DrawRun& r, const RunBook& bk) { return r.pass == bk.pass && r.rt_serial == bk.rt_serial; }
/// (v1.4.6) What the first draw of a pass asks for besides: how its depth is to lie, and the depth textures it reads (in whichever layout they are now)
struct RunOpening {
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    uint32_t reads = 0;
    Texture* read[8];
};
/// Whether a draw can be none of the pass some steps came in the middle of (draw_hazards)
inline bool run_resume_hazard(uint16_t samples, uint16_t writes) { return (samples & pass_resume.written & ~writes) || (writes & pass_resume.sampled_targets); }
/// The layout the depth is held in where the pass that is to begin goes on from, as draw() asks it: the open one's, or the one some steps came in the middle of (where it can go on)
inline bool run_open_read_only(VkCommandBuffer cmd, const Pass& ps, const Targets& at, uint16_t samples, uint16_t writes) {
    return (ps.open && ps.depth == at.depth_view && ps.depth_layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL) ||
           (!ps.open && pass_resume_live(cmd) && pass_resume.depth == at.depth_view && pass_resume.depth_layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL && !run_resume_hazard(samples, writes));
}

/// (v1.4.1) A way kept from another pass, made right for a draw of the open one: what hung on that pass is asked again, as draw() asks it, and its buffers are to be
/// looked at anew. Its pipeline now; null: only the whole way will do (why). is: the program's translation for this draw, where it is not the way's; opening: for the first draw of
/// a pass that is to begin (nothing is recorded here)
[[gnu::noinline]] PipeEntry* run_renew(VkCommandBuffer cmd, const NvnState& s, const DrawArgs& d, RunBook& bk, DrawRun& r, const Pass& ps, RunWhy& why, const Program*& is, RunOpening* opening) {
    const auto no = [&](RunWhy w) { return why = w, nullptr; };
    RunShape& sh = *r.shape;
    Program& p = *r.p;
    uint8_t types[8];
    color_types_of(cached_targets, types);
    if (sh.each_pass) return no(kRunFirst);
    if (is = ahead_program(s, ProgramKind::Graphics, types, cached_targets); is != &p) return no(kRunProgram);
    r.pass = -1;   // (until it is whole)
    for (uint32_t i = 0; i < r.n; i += 8) __builtin_prefetch(r.packed + i * 24, 1), __builtin_prefetch(r.packed + i * 24 + 64, 1), __builtin_prefetch(r.packed + i * 24 + 128, 1);   // (it may lie cold since then)
    for (uint32_t i = 0; i < r.n; i += 2) __builtin_prefetch(&r.at[i], 1);
    PipeEntry* const entry = ahead_pipeline(p, s, cached_targets, r.topo, types);
    if (!entry->ready.load(std::memory_order_acquire) || !entry->pipeline.load(std::memory_order_acquire)) return no(kRunState);
    // its textures, each of them looked up (and brought up to date, once a submission)
    const uint64_t registered = registrations_generation(), samplers = sampler_registrations_generation(), gone = texture_destroy_generation();
    const uint32_t epoch = texture_epoch();
    uint64_t destroyed = gone;
    uint16_t samples = 0;
    r.registered = registered, r.samplers = samplers, r.destroyed = gone, r.epoch = epoch, r.movable = 0;
    if (sh.textures) {
        const bool defer = !character_draw(s, d);
        tex_desc_memo::State& memo = tex_desc_memo_tls();
        tex_desc_memo::sync_generations(memo, registered, samplers, texture_slot_version, desc_span_fast_on());   // (as build_descriptors begins)
        const auto touch = [&](tex_desc_memo::State& st, tex_desc_memo::Entry& e, uint32_t at, bool defer) { tex_desc_touch_slow(st, e, at, defer, &destroyed); };
        for (uint64_t left = sh.textures; left; left &= left - 1) {
            const uint32_t i = (uint32_t)__builtin_ctzll(left);
            const RunBuf& b = sh.buf[i];
            const uint32_t h = r.handle[i] = run_handle(s, b);
            if (!b.c2) run_through(s, b, r, i);
            if (b.nothing) continue;   // (its descriptor names nothing, whatever it says)
            const VkImageViewType vt = view_type(b.tex->type);
            tex_desc_memo::HitResult hr;
            if (!tex_desc_memo::lookup(memo, h, vt, b.tex->is_depth, defer, epoch, destroyed, tex_desc_exact_stale, dummies.view[(int)vt], hr, texture_still_resolved, tex_desc_zero_sampler,
                                       touch, texture_slot_version) || hr.nonzero_dummy)
                return no(kRunTexture);
            uint16_t targets = 0;
            if (!run_readable(hr, targets, opening != nullptr)) return no(kRunPlace);
            if (hr.depth_tex && opening) {
                if (opening->reads == std::size(opening->read)) return no(kRunPlace);
                opening->read[opening->reads++] = hr.depth_tex;
            } else if (hr.depth_tex) texture_transition_layout(cmd, hr.depth_tex, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);   // (it is in it: noted, as draw() does)
            std::memcpy(r.packed + i * 24, &hr.img, 20);
            if (targets) samples |= targets;
            else r.movable |= 1ull << i;
        }
        if (registrations_generation() != registered || texture_destroy_generation() != gone || sampler_registrations_generation() != samplers) return no(kRunTexture);
        std::memcpy(r.tex_gen, s.tex_gen, sizeof r.tex_gen);
    }
    if (!opening && (!ps.open || st_passes != bk.pass)) return no(kRunPass);   // (one brought up to date may have ended it)
    // what it does to the pass's targets (draw_hazards), and how its depth is to lie for that (draw())
    uint16_t writes = 0;
    for (int i = 0; i < cached_targets.n; i++)
        if (cached_targets.color[i] && target_write_mask(p, s, i)) writes |= (uint16_t)(1u << i);
    if (depth_writes_enabled(s, cached_targets)) writes |= 1u << 8;
    if (samples & writes) return no(kRunFeedback);
    if (cached_targets.depth) {
        const VkImageLayout held = depth_attachment_layout((samples & 1u << 8) != 0, (writes & 1u << 8) != 0,
                                                           opening ? run_open_read_only(cmd, ps, cached_targets, samples, writes) : ps.depth_layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
        if (opening) opening->layout = held;
        else if (held != ps.depth_layout) return no(kRunLayout);
    }
    const RunKind kind = run_kind(p, sh, samples, cached_targets.n);
    if (!run_kind_on(kind, sh, samples)) return no(kRunCall);
    if (r.recording != bk.recording) {   // (the program's own words: one copy a recording; and what was copied for the game's buffers was copied into that one's streams)
        r.placed = r.noted = 0;
        run_gens_set(r, RunGens{~0ull, 0, 0, 0});
        for (uint32_t i = 0; i < sh.n; i++)
            if (const RunBuf& b = sh.buf[i]; b.kind == RunBuf::kUniform && b.index == 1) {
                const VkDescriptorBufferInfo words = uniform_range(s, *b.st, 1);
                std::memcpy(r.packed + i * 24, &words, 24);
            }
        r.recording = bk.recording;
    }
    r.kind = kind, r.writes = writes, r.samples = samples, r.entry = entry, r.pipeline = entry->pipeline.load(std::memory_order_acquire), r.prog_gen = state_prog_vattr_gen(s);
    const uint8_t* const state = reinterpret_cast<const uint8_t*>(&s);   // (it may have been one in a state near this)
    std::memcpy(r.state1, state + DrawRun::kAt1, sizeof r.state1), std::memcpy(r.state2, state + DrawRun::kAt2, sizeof r.state2);
    bk.state_of[r.no] = run_state_hash(s);
    if (!opening) r.pass = bk.pass, r.rt_serial = bk.rt_serial;   // (else once it is open)
    return entry;
}

/// (v1.4.6) The pass begins, for its first draw: what draw() does between its descriptors and its binds (draw_hazards, the depth textures it reads, begin_pass), by the same functions.
/// True where the open one goes on: the game set the same targets again, or cleared them
inline bool run_goes_on(const Pass& ps, const Targets& at, VkImageLayout layout) {
    return ps.open && (!at.depth || ps.depth_layout == layout) &&
           draw_overhead_lean::pass_targets_eq(ps.color, ps.n, ps.depth, ps.width, ps.height, at.color_view, at.n, at.depth_view, at.width, at.height);
}
void run_open(VkCommandBuffer cmd, const DrawRun& r, const RunOpening& o) {
    Pass& ps = pass();
    Targets at = cached_targets;
    at.depth_layout = o.layout;
    if (!ps.open && pass_resume_live(cmd) && run_resume_hazard(r.samples, r.writes)) pass_resume_drop();
    for (uint32_t i = 0; i < o.reads; i++) {
        if (o.read[i]->layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL) end_pass(cmd);
        texture_transition_layout(cmd, o.read[i], VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
    }
    if (!run_goes_on(ps, at, o.layout)) begin_pass(cmd, at);
    if (!ps.first_prog) ps.first_prog = r.p->key;
}
/// The next draw. True: drawn. False: the whole way, compared with what is in `check` when that is armed
bool draw_run_next(VkCommandBuffer cmd, const NvnState& s, const DrawArgs& d, RunBook& bk, RunCheck& check) {
    // (whatever is not drawn here goes the whole way: no way is the last one's then, and what streams it binds is not known here)
    DrawRun* r = bk.cur;
    Pass& ps = pass();
    CmdBound& cb = bound();
    uint64_t vb_stamp = g_co_tail ? ~0ull : bk.vb_stamp;   // (in the tail nothing bound before stands)
    bk.cur = nullptr, bk.vb_stamp = ~0ull;
    const bool here = cmd == bk.cmd && st_passes == bk.pass && s.rt_serial == bk.rt_serial && targets_serial == s.rt_serial, opens = runs_on(kRunOpens) && !(here && ps.open);
    if (!here && !opens) return bk.on = false, run_no(bk, kRunPass);
    if (!s.has_prog || d.mesh || d.indirect || d.count <= 0 || (d.indexed && d.itype == 0 && !dev.index_uint8) || dump_on()) return run_no(bk, kRunCall);
    if (g_co_tail && !runs_on(kRunLate)) return run_no(bk, kRunTail);
    Pushed& pd = pushed()[0];
    // (v1.4.6: where nothing is known to be bound, as at the start of a command buffer, all of it is bound, as by a draw the whole way)
    const bool bare = !cb.dyn_valid || !cb.vb_valid || cmd != bk.cmd;
    if (!opens && (!ps.open || (bare && !runs_on(kRunOpens)))) return run_no(bk, kRunKept);
    if (bare) vb_stamp = ~0ull;
    RunOpening opening;
    if (opens) {   // (the pass's first: its targets are resolved as draw() has them, and the way is one for targets of their sort)
        r = nullptr;
        const Targets& at = (targets(const_cast<NvnState&>(s)), cached_targets);
        if (!(at.n || at.depth) || !at.width || !at.height || at.has_block_images || at.rt_serial != s.rt_serial) return run_no(bk, kRunPass);
        bk.turn_to(cmd, -2, s.rt_serial, run_targets_key(s.rt), run_targets_sort(at));
    }
    const uint64_t gen = state_prog_vattr_gen(s);
    const uint8_t* const state = reinterpret_cast<const uint8_t*>(&s);
    const bool jumps = runs_on(kRunJump);
    PipeEntry* restate = nullptr;
    bool jump = false, renewed = false;
    // (v1.4.4: another program's number says at once that it is not: the words themselves lay cold in the way before)
    const bool alike = r && bk.cur_prim == d.prim && ((gen && gen == bk.cur_gen) || (s.prog.serial == bk.cur_serial && !std::memcmp(&s.prog, &r->prog, sizeof r->prog)));
    const uint64_t is = alike || jumps ? run_state_hash(s) : 0;
    if (!alike || bk.state_of[r->no] != is) {
        bool near = alike && run_state_near(state, *r, cached_targets.n);
        if (jumps) {
            DrawRun* const last = near ? r : nullptr;
            const RunWhy why = alike ? kRunState : r ? kRunProgram : kRunFirst;
            r = run_find(bk, s, d.prim, is, near);
            if (last && near) r = last;   // (of those near it the last one's own)
            if (!r) return run_no(bk, why);
            jump = r != last;
        } else if (!near) {
            return run_no(bk, !r ? kRunFirst : alike ? kRunState : kRunProgram);
        }
        if (near && run_right(*r, bk) && !(restate = run_restate(s, *r))) return run_no(bk, kRunState);
    }
    if (!run_right(*r, bk) || (r->shape->textures && (registrations_generation() != r->registered || texture_destroy_generation() != r->destroyed ||
                                                      sampler_registrations_generation() != r->samplers || texture_epoch() != r->epoch))) {
        if (!jumps || !runs_on(kRunAgain)) return run_no(bk, !run_right(*r, bk) ? kRunFirst : kRunSlots);
        for (bool again = false;; again = true) {
            RunWhy why = kRunFirst;
            const Program* other = nullptr;
            restate = run_renew(cmd, s, d, bk, *r, ps, why, other, opens ? &(opening = {}) : nullptr);
            if (restate) {
                run_st.other_ways += again;
                break;
            }
            // (v1.4.6: translated otherwise for these targets or textures: that translation's own way, where there is one)
            bool nearly = false;
            DrawRun* const own = !again && why == kRunProgram && other ? run_find(bk, s, d.prim, is, nearly, other) : nullptr;
            if (!own) return run_no(bk, why);
            r = own;
        }
        jump = renewed = true;
    }
    if (!jump && (bare || !run_bound(*r, cmd, cb, pd))) {
        if (!jumps) return run_no(bk, kRunKept);
        jump = true;
    }
    const RunKind kind = opens ? kRunOpens : g_co_tail ? kRunLate : r->kind == kRunTabled ? kRunTabled : renewed ? kRunAgain : jump ? kRunJump : r->kind;
    if (!runs_on(r->kind) || (opens && r->shape->tables)) return run_no(bk, kRunCall);   // (a table's textures are the lights' shadow maps: brought over by the whole way)
    if (jump && (!opens || run_goes_on(ps, cached_targets, opening.layout)) && run_hazard(*r, ps)) return run_no(bk, kRunHazard);
    RunShape& sh = *r->shape;
    Program& p = *r->p;
    PipeEntry* const entry = restate ? restate : r->entry;
    VkPipeline pl = jump || restate ? entry->pipeline.load(std::memory_order_acquire) : r->pipeline;
    if (jump && (!pl || !entry->ready.load(std::memory_order_acquire))) return run_no(bk, kRunState);
    SnowPipe* snowed = nullptr;   // (draw_snow.h: the Christmas event's snow on the ground)
    int snow_slot = -1;
    if (snow::wanted()) [[unlikely]] {
        const auto slot = [&] { return snow::slot_of(snow_camera(s, p).addr, cached_targets.width, cached_targets.height); };
        if (!jump && !restate) {
            if (pl != entry->pipeline.load(std::memory_order_relaxed) && slot() != cb.snow_slot) return run_no(bk, kRunCall);   // (another camera than the one bound)
        } else if ((snowed = snow_pipe(*entry, p, s, cached_targets, r->topo))) {
            if ((snow_slot = slot()) < 0) return run_no(bk, kRunCall);   // (its camera's block is made by the whole way, before the pass)
            pl = snowed->pipeline;
        }
    }
    std::optional<SkinnedDraw> skinned;   // (a moving model's, for frame generation and the upscalers: as draw() has it)
    if (draw_overhead_lean::skin_check_needed(env_temporal_or_fg(), opts.dlss, opts.framegen, upscaler_rows::OFF)) [[unlikely]] {
        // (after JustinPries, Longshot-Trinity #9: with FSR 3.1, FSR 4 or XeSS every draw went the whole way here, for the passes that come between draws. Only NVIDIA's DLAA before the
        // bloom does (temporal_pre_bloom): the others draw at the network's dispatch, and with RX_VK_REACTIVE's copies no draw comes here, draw_runs_begin_recording)
        if (opts.dlss_pre_bloom && temporal_hdr_input()) return run_no(bk, kRunCall);
        skin_check(s, p, d, cached_targets, skinned.emplace());
        // (a hidden mesh's depth draw is left out, as draw() does it: nothing of this draw is recorded yet, and the next takes no way up from it, as bk.cur is none. One that goes the
        // whole way after this is counted by the rule twice, which it does not mind: it asks whether there were any)
        if (draw_overhead_lean::hidden_depth_draw_needed(temporal_hidden_mesh_mode(), skinned->depth != nullptr, hidden_meshes_one != nullptr && hidden_meshes_one->t.active()) &&
            hidden_depth_draw(p, s, d, cached_targets, skinned->depth != nullptr))
            return st_skipped++, run_st.left_out++, true;
    }
    const VkIndexType itype = d.itype == 0 ? VK_INDEX_TYPE_UINT8_EXT : d.itype == 1 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;
    const uint32_t unit = d.itype == 0 ? 1 : d.itype == 1 ? 2 : 4;
    const uint64_t index_bytes = (uint64_t)d.count * unit;
    if (g_co_tail) run_gens_set(*r, RunGens{~0ull, 0, 0, 0});   // (all of it is asked for anew)
    const RunGens gens = RunGens::now();
    RunWhy unlike = kRunTexture;
    int images = !renewed && sh.textures && (sh.from_memory || std::memcmp(s.tex_gen, r->tex_gen, sizeof r->tex_gen)) ? run_textures(cmd, s, d, *r, gens == run_gens(*r), unlike) : 0;   // (its textures may be others)
    if (sh.tables && images >= 0) {   // (and its tables')
        const int tables = run_draw_tables(cmd, s, *r, bk.pass, gens, unlike);
        images = tables < 0 ? -1 : images | tables;
    }
    const int buffers = images < 0 ? -1 : run_buffers(s, *r, gens);
    if (g_co_tail) run_gens_set(*r, RunGens{~0ull, 0, 0, 0});   // (nor does what is bound there stand for the next)
    if (buffers < 0 || (!opens && (!ps.open || st_passes != bk.pass))) return run_no(bk, images < 0 ? unlike : kRunBuffer);
    BufferRef ib;
    if (d.indexed && !(ib = geometry_bind(d.ibuf, index_bytes))) return run_no(bk, kRunBuffer);
    if (!cb.vb_valid) std::memset(&cb.vb, 0xff, sizeof cb.vb);   // (every stream is another than what is bound)
    uint32_t lo, hi;
    if (run_st.all_checked[kind] < 2000 || sh.checks < 16 || (++run_st.turn & run_st.one_in[kind]) == 0) [[unlikely]] {
        std::memcpy(check.packed, r->packed, r->n * 24), check.vb = cb.vb, check.shape = &sh;
        for (uint32_t j = 0; j < sh.tables; j++) std::memcpy(check.table[j], r->table[j]->packed, sh.table[j].tex->count * 24);
        run_vertices(s, bk, vb_stamp, check.vb, lo, hi);
        bk.vb_stamp = ~0ull;   // (they are bound by the whole way)
        check.n = r->n, check.textures = sh.textures, check.draws = ps.draws, check.which_pass = bk.pass, check.p = r->p, check.entry = entry;
        check.kind = kind, check.of = r->kind, check.jump = jump, check.restated = restate != nullptr, check.moved = images > 0 && !run_empty(*r), check.indexed = d.indexed, check.itype = itype;
        check.ib = ib, check.ib_bytes = index_bytes, check.writes = r->writes, check.samples = r->samples;
        check.dyn = cb.dyn;
        std::memcpy(check.push, cb.push_data, sizeof check.push);
        check.opens = opens, check.layout = opening.layout;
        check.state = &s, check.gens = RunGens::now(), check.fresh = r->fresh, check.ibuf = d.ibuf;
        check.whole_n = bk.whole_n, check.armed = true, sh.checks++;
        return run_no(bk, kRunCheck);
    }
    if (opens) run_open(cmd, *r, opening), bk.pass = r->pass = st_passes, r->rt_serial = bk.rt_serial;
    if ((jump || images | buffers) && !run_send(cmd, *r, pd)) return run_no(bk, kRunBuffer);
    // (from here on it is drawn)
    cb.desc.valid = false;   // (the next draw that goes the whole way builds its own)
    if (jump || restate) {
        if (pr_keep()) {   // (grapnel, PR1: the area it was last drawn in)
            const uint32_t a = pr_area.load(std::memory_order_relaxed);
            if (entry->area.load(std::memory_order_relaxed) != a) entry->area.store(a, std::memory_order_relaxed);
        }
        if (pl != cb.pipeline) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pl), cb.pipeline = pl, cb.snow_layout = VK_NULL_HANDLE;
            if (cb.push_valid && p.push_stages != cb.push_stages) cb.push_valid = false;   // (as draw() has it)
        }
        if (snowed) [[unlikely]] snow_bind(cmd, *snowed, snow_slot);
        dynamic_state_of_draw(cmd, s, cached_targets, r->topo, false, p);
        if (renewed) {
            run_st.renewed++;
        } else if (restate) {
            std::memcpy(r->state1, state + DrawRun::kAt1, sizeof r->state1), std::memcpy(r->state2, state + DrawRun::kAt2, sizeof r->state2);
            bk.state_of[r->no] = is;
            run_st.restated++;
        }
        ps.sampled_targets |= r->samples, ps.sampled_alone |= (uint16_t)(r->samples & ~r->writes), ps.written |= r->writes;   // (as draw() notes its own; the pass may not have heard of a way made right for it)
        r->entry = entry, r->pipeline = pl;
    }
    run_vertices(s, bk, vb_stamp, cb.vb, lo, hi);
    if (g_co_tail) bk.vb_stamp = ~0ull;
    if (lo < hi) {
        vkCmdBindVertexBuffers2(cmd, lo, hi - lo, cb.vb.b + lo, cb.vb.o + lo, cb.vb.z + lo, cb.vb.s + lo);
        cb.vertex_set.on = false, cb.vb_valid = true;
    }
    if (jump) {
        push_constants(cmd, p, &cached_targets);
        ps.prog = p.key;
    } else {
        frame_overlap_op(sh.follows && p.uses_push);   // (as push_constants says it)
        if (sh.follows && p.uses_push && g_co_on) memory_co_in_place(kCoPointers, p.key);
    }
    draw_scene_notes(s, cached_targets);
    if (skinned && skinned->depth) [[unlikely]] temporal_note_skinned_draw(*skinned);
    if (gprof_on()) [[unlikely]] gprof_run(cmd, p.key);   // (which program's draws the graphics chip is timed at, vk_gprof.h)
    OccGuard occ(cmd, d);
    if (!bk.complete) occ.drop(kOccVertexInput);
    if (d.indexed) {
        const uint32_t first = bind_index_at(cmd, ib, unit, itype);
        occ.issue();
        COND_DRAW(vkCmdDrawIndexed(cmd, (uint32_t)d.count, (uint32_t)std::max(1, d.instances), first, d.base_vertex, (uint32_t)d.base_instance));
    } else {
        occ.issue();
        COND_DRAW(vkCmdDraw(cmd, (uint32_t)d.count, (uint32_t)std::max(1, d.instances), (uint32_t)d.first, (uint32_t)d.base_instance));
    }
    st_draws++, ps.draws++, run_st.drawn[kind]++, sh.drawn++, run_st.moved += images;
    bk.stands(r);
    return true;
}

/// A plain draw went the whole way: how it was drawn is kept for the ones to come in its pass. From a program's second in a pass; from its first when its draws came
/// again often so far. at: its targets; samples: which of them it reads; writes: and writes
void draw_run_begin(VkCommandBuffer cmd, const NvnState& s, const DrawArgs& d, Program& p, PipeEntry* entry, VkPipeline pipeline, VkPrimitiveTopology topo, const Targets& at, uint16_t samples,
                    uint16_t writes) {
    RunBook& bk = run_book();
    const RunWhy why = bk.why;
    bk.why = kRunFirst;
    const bool again = bk.last == &p && bk.last_pass == st_passes;
    bk.last = &p, bk.last_pass = st_passes, bk.whole_entry = entry, bk.whole_n++, bk.whole_writes = writes, bk.whole_samples = samples;
    if (!g_draw_runs) return;
    run_st.whole++;
    // (its targets are the state's own: the pass is one the ways are for)
    const Pass& ps = pass();
    const bool ours = (at.n || at.depth) && at.rt_serial == s.rt_serial && targets_serial == s.rt_serial && ps.open, across = runs_on(kRunJump) && runs_on(kRunAgain);
    if (ours && (bk.pass != st_passes || bk.cmd != cmd || bk.rt_serial != s.rt_serial)) {
        if (!across) bk.forget();
        bk.turn_to(cmd, st_passes, s.rt_serial, run_targets_key(s.rt), run_targets_sort(at));
    }
    if (ours && across && bk.live()) bk.on = true;   // (those of the passes before)
    RunShape& sh = *run_shape(p);
    const auto no = [&](RunWhy w) { run_st.why[w]++, sh.whole++, sh.whys[w == kRunSeldom ? why : w]++; };   // (by the program: what the short way said of it, where it is no longer asked each time)
    if (sh.never >= 0) return no((RunWhy)sh.never);
    if (g_co_tail && !runs_on(kRunLate)) return no(kRunTail);
    const RunKind kind = run_kind(p, sh, samples, at.n);
    if (!run_kind_on(kind, sh, samples) || d.prim == NVN_DRAW_PRIMITIVE_QUADS || dump_on()) return no(sh.tables && !runs_on(kRunTabled) ? kRunTables : kRunCall);
    if (samples & writes) return no(kRunFeedback);
    if (!ours) return no(kRunKept);
    // (and the next like it asks nothing of the pass: draw_hazards has nothing to say then)
    if ((samples & ps.written & ~writes) || (writes & ps.sampled_targets)) return no(kRunHazard);
    const bool seen = sh.pass == st_passes || (across && sh.pass >= 0 && !sh.each_pass);
    sh.pass = st_passes;
    if (sh.begun >= 4096) sh.begun /= 2, sh.drawn /= 2;
    if (!again && !seen && !(sh.begun >= 8 && sh.drawn >= sh.begun / 2)) return no(why);
    if (sh.begun >= 64 && sh.drawn < sh.begun / 8 && (++run_st.tries & 15)) return no(kRunSeldom);
    const CmdBound& cb = bound();
    const DescTemplate* const dt = desc_template_for(p);
    if (!cb.vb_valid || !cb.dyn_valid || cb.pipeline != pipeline || !dt || !(p.push ? dt->push_tpl[0] : dt->set_tpl) || dt->data_bytes != sh.units * 24 || (p.push && pushed()[0].cmd != cmd)) return no(kRunKept);
    bool near = false;
    const uint64_t is = run_state_hash(s);
    DrawRun* r = run_find(bk, s, d.prim, is, near, &p);
    if (r && near) r = nullptr;
    const bool known = r != nullptr;
    if (!known && !(r = bk.place())) return no(kRunMany);   // (taken below, once it is whole)
    alignas(32) uint8_t space[RunShape::kUnits * 24];
    const uint8_t* const packed = run_whole_packed(p, sh.units, space);
    if (!packed) return no(kRunKept);
    r->registered = registrations_generation(), r->destroyed = texture_destroy_generation(), r->samplers = sampler_registrations_generation(), r->epoch = texture_epoch();
    r->pass = -1;   // (until it is whole)
    r->movable = r->placed = r->noted = 0;
    const bool defer = !character_draw(s, d);   // (as run_textures)
    bool good = true;
    for (uint64_t left = sh.textures; left && good; left &= left - 1) {
        const uint32_t i = (uint32_t)__builtin_ctzll(left);
        const RunBuf& b = sh.buf[i];
        const uint32_t handle = r->handle[i] = run_handle(s, b);
        if (!b.c2) run_through(s, b, *r, i);
        if (b.nothing) continue;   // (no texture there, whatever it says)
        VkDescriptorImageInfo t;
        std::memcpy(&t, packed + sh.unit(i) * 24, sizeof t);
        if (!handle) {   // (nothing bound: the stand-in, as for the next that has nothing there; another may have something)
            if (t.imageLayout == VK_IMAGE_LAYOUT_GENERAL) r->movable |= 1ull << i;
            continue;
        }
        const VkImageViewType vt = view_type(b.tex->type);
        const auto k = tex_desc_memo::peek(tex_desc_memo_tls(), handle, vt, b.tex->is_depth, defer, r->destroyed, tex_desc_exact_stale, dummies.view[(int)vt], texture_still_resolved, texture_slot_version);
        good = k.hit && !k.nonzero_dummy && k.img.imageView == t.imageView && k.img.sampler == t.sampler && k.img.imageLayout == t.imageLayout;   // (else not what was bound a moment ago)
        if (good && !run_target_bits(k.tex)) r->movable |= 1ull << i;
    }
    for (uint32_t j = 0, from = 0; j < sh.tables && good; j++) {   // (a table is what the whole way has just bound, or this draw is not kept)
        RunTable* const t = run_table_now(s, sh.table[j], p.key, RunGens::now(), !g_co_tail);
        good = run_table_ready(cmd, *t, st_passes);
        for (uint32_t k = 0, at = sh.table[j].before + from; k < t->count && good; k++) good = !std::memcmp(t->packed + k * 24, packed + (at + k) * 24, 20);
        r->table[j] = t, r->table_version[j] = t->version, r->table_first[j] = t->first, from += t->count;
    }
    if (!good) {
        return no(kRunTexture);   // (one that is known is to be renewed: its pass)
    }
    r->pass = st_passes, r->rt_serial = bk.rt_serial, r->recording = bk.recording;
    r->kind = kind, r->prim = d.prim, r->topo = topo, r->n = sh.n, r->writes = writes, r->samples = samples;
    r->p = &p, r->shape = &sh, r->entry = entry, r->pipeline = pipeline, r->tpl = p.push ? dt->push_tpl[0] : dt->set_tpl;
    r->prog = s.prog, r->prog_gen = state_prog_vattr_gen(s);
    run_gens_set(*r, RunGens{~0ull, 0, 0, 0});
    std::memcpy(r->tex_gen, s.tex_gen, sizeof r->tex_gen);
    const uint8_t* const state = reinterpret_cast<const uint8_t*>(&s);
    std::memcpy(r->state1, state + DrawRun::kAt1, sizeof r->state1), std::memcpy(r->state2, state + DrawRun::kAt2, sizeof r->state2);
    bk.state_of[r->no] = is;
    if (!sh.tables) std::memcpy(r->packed, packed, sh.n * 24);
    else
        for (uint32_t i = 0; i < sh.n; i++) std::memcpy(r->packed + i * 24, packed + sh.unit(i) * 24, 24);
    if (!known) {
        run_st.fresh[run_new_for(bk, s, d.prim, &p)]++;
        bk.take(r, s.prog.serial, d.prim);
        run_st.kept++;
    }
    bk.stands(r);
    bk.on = true, bk.vb_stamp = ~0ull, sh.begun++;
    no(why);
}
}   // namespace
/// (the render thread, v1.4.4) Another program is bound: the way its next draw goes, as it went here last, is asked for
void draw_run_bound(uint64_t serial) {
    const RunBook& bk = run_book();
    if (bk.on && serial != bk.cur_serial) run_place_ask(run_place_key(serial, bk.targets_key), 1);
}
void draw_runs_log(double frames) {
    if (frames <= 0 || !run_st.whole) return;
    static const char* const what[kRunKinds] = {"with a depth target alone", "with colour targets", "of programs that follow pointers", "with sets", "that read a target of theirs", "back to one kept", "back to one of an earlier pass", "in the frame's tail", "with tables of textures", "the first of their pass"};
    int64_t all = 0;
    char line[1000];
    int k = 0;
    line[0] = 0;
    for (int c = 0; c < kRunKinds; c++) {
        all += run_st.drawn[c];
        if ((run_st.drawn[c] || run_st.checked[c] || run_st.broken[c]) && k < (int)sizeof line - 130)
            k += snprintf(line + k, sizeof line - (size_t)k, "%s %.0f %s (%.1f compared, %lld equal of %lld%s)", k ? "," : "", run_st.drawn[c] / frames, what[c], run_st.checked[c] / frames,
                          (long long)run_st.all_equal[c], (long long)run_st.all_checked[c], run_st.broken[c] ? ": OFF" : "");
        run_st.drawn[c] = run_st.checked[c] = 0;
    }
    logf("vk: draws in a row (RX_VK_DRAW_RUNS): %.0f draws a frame the short way, %.0f plain ones the whole way:%s; %lld so far compared as what they read was written or bound as another; %.1f a frame left out, of a mesh that is hidden", all / frames,
         run_st.whole / frames, k ? line : " none", (long long)run_st.between, run_st.left_out / frames);
    k = 0, line[0] = 0;
    for (int w = 0; w < kRunWhys && k < (int)sizeof line - 80; w++)
        if (run_st.why[w]) k += snprintf(line + k, sizeof line - (size_t)k, "%s %s %.0f", k ? "," : "", kRunWhy[w], run_st.why[w] / frames);
    logf("vk: draws in a row, why each of the others went the whole way, a frame:%s", k ? line : " nothing");
    logf("vk: draws in a row, a frame: %.0f ways of drawing kept (%u by now), %.0f of an earlier pass made right for theirs, %.0f draws with other textures, %.0f in another state; handles in the game's memory: %.0f read, %.0f as they were", run_st.kept / frames,
         run_book().live(), run_st.renewed / frames, run_st.moved / frames, run_st.restated / frames, run_st.read / frames, run_st.unread / frames);
    k = 0, line[0] = 0;
    for (int w = 0; w < 8; w++)
        if (run_st.fresh[w]) k += snprintf(line + k, sizeof line - (size_t)k, "%s %s %.1f", k ? "," : "", kRunNew[w], run_st.fresh[w] / frames);
    logf("vk: draws in a row, what was new of the ways kept, a frame:%s; %.1f draws went by the way of another translation of theirs", k ? line : " nothing", run_st.other_ways / frames);
    if (run_st.tables) logf("vk: draws in a row, tables of textures, a frame: %.0f, for %.1f of them their program was run, %.1f times their textures looked up; %zu tables kept",
                            run_st.tables / frames, run_st.tables_asked / frames, run_st.tables_ready / frames, run_tables().all.size());
    // (v1.4.5) and by the program: the ones with the most draws the whole way, and what for
    RunShape* most[8] = {};
    for (RunShape& sh : run_shapes_store()) {
        if (!sh.whole) continue;
        RunShape* it = &sh;
        for (RunShape*& m : most)
            if (it && (!m || it->whole > m->whole)) std::swap(it, m);
    }
    k = 0, line[0] = 0;
    for (const RunShape* m : most) {
        if (!m || k >= (int)sizeof line - 200) break;
        int first = 0, second = -1;
        for (int w = 1; w < kRunWhys; w++)
            if (m->whys[w] > m->whys[first]) first = w;
        for (int w = 0; w < kRunWhys; w++)
            if (w != first && m->whys[w] && (second < 0 || m->whys[w] > m->whys[second])) second = w;
        k += snprintf(line + k, sizeof line - (size_t)k, "%s %016llx %.1f (%s %.1f", k ? ";" : "", (unsigned long long)m->key, m->whole / frames, kRunWhy[first], m->whys[first] / frames);
        if (second >= 0) k += snprintf(line + k, sizeof line - (size_t)k, ", %s %.1f", kRunWhy[second], m->whys[second] / frames);
        k += snprintf(line + k, sizeof line - (size_t)k, ")");
    }
    if (k) logf("vk: draws in a row, the programs that went the whole way most, a frame:%s", line);
    for (RunShape& sh : run_shapes_store()) sh.whole = 0, std::memset(sh.whys, 0, sizeof sh.whys);
    run_st.tables = run_st.tables_asked = run_st.tables_ready = 0;
    std::memset(run_st.why, 0, sizeof run_st.why);
    run_st.moved = run_st.restated = run_st.renewed = run_st.left_out = run_st.whole = run_st.kept = run_st.read = run_st.unread = run_st.other_ways = 0;
    std::memset(run_st.fresh, 0, sizeof run_st.fresh);   // (v1.4.9: it went on adding up, and "a frame" was the session's)
}
