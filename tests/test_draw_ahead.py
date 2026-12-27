#!/usr/bin/env python3
"""The draws prepared ahead on a second thread (Longshot Trinity v1.4.0, after PC Longshot's #4220; RX_VK_DRAW_AHEAD): gpu/vk/ahead.h's hand-over between two real threads
(tests/draw_ahead_desk_test.cpp), under the thread sanitizer too where there is one; ahead_walk.h's state beside replay()'s own lines, op by op over random streams; and
ahead_draw.h's packets on a second thread in test_prog_memo.py's world: whatever changes between the helper's look and the draw, the program taken is of what is bound by
vk_shader.cpp's own rule and the pipeline is its own. Each with one of its checks left out has to be caught. No GPU, no game."""
import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import between, block  # noqa: E402
import test_prog_memo as memo  # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]

WALK = r'''
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <vector>
#include "rx_nvn.h"
constexpr int kNvnStages = 8;
%STATE%
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
%PAYLOAD%
static void set_dyn(const NvnState&, void* to, const void* from, size_t n) { std::memcpy(to, from, n); }
static void dyn_moved(const NvnState&) {}
static void prog_moved(const NvnState&) {}
static void draw_run_bound(uint64_t) {}
static void set_vattr(NvnState& s, const uint32_t (&v)[16], int n) { std::memcpy(s.vattr, v, sizeof v), s.nvattr = n; }
static void log_stage_bind(uint32_t, int) {}
%HANDLES%
// ---- replay()'s own lines
static void real(NvnState& s, uint32_t op, const uint8_t* a, uint32_t avail) {
    struct { uint32_t op; } h{op};
    switch (op) {
%REAL%
    default: break;
    }
}
// ---- the helper's
#include "ahead_walk.h"
static uint8_t memory_[1 << 16];
struct Op { uint32_t op; std::vector<uint8_t> a; };
int main() {
    std::mt19937_64 r(5);
    const auto n = [&](int k) { return (int)(r() % (uint64_t)k); };
    static nvn_prog progs[12];
    for (int i = 0; i < 12; i++) progs[i].magic = 0x50, progs[i].nstage = (uint32_t)(i % 5), progs[i].serial = (uint64_t)i + 1, progs[i].sd[0].data = r();
    static nvn_tex texs[6];
    auto S = std::make_unique<NvnState>(), H = std::make_unique<NvnState>();
    constexpr uint32_t kOps[] = {NOP_SET_RT, NOP_BIND_PROGRAM, NOP_BIND_STATE, NOP_BIND_STATE, NOP_BIND_VATTR, NOP_BIND_VSTREAM, NOP_BIND_TEX, NOP_BIND_TEX, NOP_BIND_SAMP, NOP_BIND_IMG, NOP_DEPTH_CLAMP,
                                 NOP_RASTER_DISCARD, NOP_BIND_UBO, NOP_BIND_VBUF, NOP_VIEWPORTS, NOP_STENCIL, NOP_BIND_SSBO, NOP_RENDER_ENABLE};
    std::vector<uint8_t> a;
    for (int step = 0; step < 300000; step++) {
        const uint32_t op = kOps[n((int)(sizeof kOps / sizeof *kOps))];
        a.assign(700, 0);
        for (auto& b : a) b = n(3) ? (uint8_t)n(4) : (uint8_t)r();
        uint32_t avail = 700;
        const auto put = [&](size_t at, auto v) { std::memcpy(a.data() + at, &v, sizeof v); };
        if (op == NOP_BIND_PROGRAM) put(offsetof(nvn_p_bind_program, prog), n(8) ? (const nvn_prog*)&progs[n(12)] : (const nvn_prog*)nullptr);
        if (op == NOP_BIND_STATE) put(offsetof(nvn_p_bind_state, kind), (int32_t)n(8));
        if (op == NOP_BIND_VATTR) put(offsetof(nvn_p_bind_vattr, n), (int32_t)n(17));
        if (op == NOP_BIND_VSTREAM) put(offsetof(nvn_p_bind_vstream, n), (int32_t)n(17));
        if (op == NOP_BIND_TEX || op == NOP_BIND_SAMP || op == NOP_BIND_IMG) {
            nvn_p_bind_handles b{};
            b.stage = n(10) - 1, b.first = n(134) - 2, b.n = n(34);
            for (int i = 0; i < 32; i++) b.h[i] = (uint64_t)n(3);
            std::memcpy(a.data(), &b, sizeof b);
            if (n(6) == 0) avail = (uint32_t)(offsetof(nvn_p_bind_handles, h) + 8 * (size_t)n(8));   // (one cut short: the rest reads as zeros)
        }
        if (op == NOP_SET_RT) {
            nvn_p_set_rt rt{};
            rt.n = n(4), rt.color[0] = &texs[n(6)], rt.depth = n(2) ? &texs[n(6)] : nullptr, rt.has_cview[0] = (uint8_t)n(2);
            std::memcpy(a.data(), &rt, sizeof rt);
        }
        real(*S, op, a.data(), avail);
        ahead_state(*H, op, a.data(), avail);
        const auto same = [&](const auto& x, const auto& y) { return !std::memcmp(&x, &y, sizeof x); };
#define SAME(f) if (!same(S->f, H->f)) { fprintf(stderr, "FAIL: op %u at step %d: " #f " is not replay()'s\n", op, step); return 1; }
        SAME(prog) SAME(has_prog) SAME(blend) SAME(color) SAME(chmask) SAME(ms) SAME(poly) SAME(vattr) SAME(nvattr) SAME(vstream) SAME(tex) SAME(samp) SAME(img) SAME(rt) SAME(rt_serial)
        SAME(depth_clamp) SAME(raster_discard)
        // (a stage's textures another number whenever they are others: never the same number for others)
        static uint64_t last_real[kNvnStages], last_helper[kNvnStages];
        for (int k = 0; k < kNvnStages; k++) {
            if ((S->tex_gen[k] != last_real[k]) != (H->tex_gen[k] != last_helper[k])) { fprintf(stderr, "FAIL: step %d: a stage's textures moved for one alone\n", step); return 1; }
            last_real[k] = S->tex_gen[k], last_helper[k] = H->tex_gen[k];
        }
    }
    // ---- a walk through command buffers: the draws in order, each once, with the state as it is there, from the middle of one too
    struct Fake {
        enum Place { kOff, kLate, kReady };
        uint32_t off_at = ~0u, late_until = 0;
        Place place(uint32_t n) const { return n >= off_at ? kOff : n <= late_until ? kLate : kReady; }
    };
    std::vector<std::vector<uint8_t>> bufs(5);
    std::vector<const uint8_t*> draws;
    std::vector<int> serials, prims;
    const auto add = [&](std::vector<uint8_t>& b, uint32_t op, const void* p, size_t size) {
        const size_t at = b.size(), all = (8 + size + 7) & ~(size_t)7;
        b.resize(at + all);
        nvn_op_hdr h{};
        h.op = (decltype(h.op))op, h.size = (decltype(h.size))all;
        std::memcpy(b.data() + at, &h, sizeof h);
        if (size) std::memcpy(b.data() + at + 8, p, size);
        return at;
    };
    std::vector<std::vector<size_t>> at(5);
    std::vector<std::vector<std::pair<int, int>>> what(5);
    int bound = 0;
    bool discard = false;
    for (int b = 0; b < 5; b++) {
        for (int k = 0; k < 200; k++) {
            switch (n(6)) {
            case 0: { nvn_p_bind_program p{}; bound = 1 + n(11), p.prog = &progs[bound]; if (!progs[bound].nstage) p.prog = &progs[bound = 1]; add(bufs[b], NOP_BIND_PROGRAM, &p, sizeof p); break; }
            case 1: { nvn_p_flag f{}; discard = n(4) == 0, f.value = discard; add(bufs[b], NOP_RASTER_DISCARD, &f, sizeof f); break; }
            case 2: { nvn_p_bind_buf u{}; u.stage = n(5), u.index = n(16), u.addr = (uint64_t)(n(5) ? n(1 << 16) : (1 << 16) + n(4096)), u.size = (uint64_t)n(3000); add(bufs[b], NOP_BIND_UBO, &u, sizeof u); break; }
            case 3: { nvn_p_draw d{}; d.prim = n(6); at[b].push_back(add(bufs[b], NOP_DRAW, &d, sizeof d)); what[b].push_back({bound && !discard ? (int)progs[bound].serial : 0, d.prim}); break; }
            case 4: { nvn_p_draw_idx d{}; d.prim = n(6); at[b].push_back(add(bufs[b], NOP_DRAW_IDX, &d, sizeof d)); what[b].push_back({bound && !discard ? (int)progs[bound].serial : 0, d.prim}); break; }
            default: { nvn_p_draw_mesh m{}; add(bufs[b], NOP_DRAW_MESH, &m, sizeof m); }   // (no plain draw: not counted)
            }
        }
        add(bufs[b], NOP_END, nullptr, 0);
    }
    const uint64_t handles[6] = {(uint64_t)(uintptr_t)bufs[0].data(), 0, (uint64_t)(uintptr_t)bufs[1].data(), (uint64_t)(uintptr_t)bufs[2].data(), (uint64_t)(uintptr_t)bufs[3].data(), (uint64_t)(uintptr_t)bufs[4].data()};
    const int buf_of[6] = {0, -1, 1, 2, 3, 4};
    for (int turn = 0; turn < 200; turn++) {
        AheadJob job{handles, 6, turn % 6, nullptr};
        size_t skip = 0;
        if (turn % 3 == 2 && buf_of[job.cb] >= 0 && at[buf_of[job.cb]].size() > 4) skip = 3, job.p = bufs[buf_of[job.cb]].data() + at[buf_of[job.cb]][3];
        std::vector<std::pair<const uint8_t*, std::pair<int, int>>> want;
        for (int c = job.cb; c < 6; c++)
            if (buf_of[c] >= 0) for (size_t k = c == job.cb ? skip : 0; k < at[buf_of[c]].size(); k++) want.push_back({bufs[buf_of[c]].data() + at[buf_of[c]][k], what[buf_of[c]][k]});
        Fake desk;
        if (turn % 4 == 1) desk.off_at = 1 + (uint32_t)n((int)want.size());
        if (turn % 5 == 1) desk.late_until = (uint32_t)n((int)want.size());
        NvnState s{};
        AheadWarm warm;
        warm.base = memory_, warm.end = sizeof memory_;
        uint32_t last = 0;
        bool known = false;   // (what was bound before a job that begins in the middle is not in this one's)
        ahead_walk(job, s, desk, warm, [&](const NvnState& now, int prim, uint32_t k, const uint8_t* op) {
            CHECK(k > last && k <= want.size() && k < desk.off_at && op == want[k - 1].first);
            for (uint32_t m = last + 1; m < k; m++) if (known) CHECK(want[m - 1].second.first == 0);   // (passed over: nothing bound, or nothing rasterized)
            last = k;
            if (prim < 0) { CHECK(k <= desk.late_until); return; }
            CHECK(k > desk.late_until && prim == want[k - 1].second.second && now.has_prog && !now.raster_discard);
            if (known || (int)now.prog.serial == want[k - 1].second.first) known = true;
            CHECK(!known || (int)now.prog.serial == want[k - 1].second.first || !want[k - 1].second.first);
        });
        if (desk.off_at == ~0u)   // (to the end)
            for (uint32_t m = last + 1; m <= want.size(); m++) CHECK(known && want[m - 1].second.first == 0);
    }
    puts("OK");
}
'''
WALK_BROKEN = {
    "a program unbound": ("s.has_prog = b.prog != nullptr && b.prog->nstage > 0;", "s.has_prog = true;"),
    "a target's blending": ("s.blend[st.target & 7] = st;", "s.blend[0] = st;"),
    "the attributes past the last": ("std::memset(s.vattr, 0, sizeof s.vattr);", ""),
    "how many images a stage has": ("op == NOP_BIND_IMG ? 32 : 128", "128 - 64"),
    "handles that are the same": ("if (!handles_unchanged(to + b.first, b.h, n)) s.tex_gen", "s.tex_gen"),
    "a stage past the last": ("b.stage >= kNvnStages", "b.stage > 40"),
    "nothing rasterized": ("if (s.has_prog && !s.raster_discard) prepare", "if (s.has_prog) prepare"),
    "where in the first one": ("int cb = job.cb; cb < job.n; cb++, p = nullptr", "int cb = job.cb; cb < job.n; cb++"),
    "an empty command buffer": ("if (!job.handles[cb]) continue;", "if (!job.handles[cb]) return;"),
}

RULES = r'''
struct PipeEntry { uint64_t key = 0; };
enum VkSampleCountFlagBits { VK_SAMPLE_COUNT_1_BIT = 1 };
enum VkPrimitiveTopology { VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST = 3 };
struct Targets { VkFormat color_format[8]{}; VkFormat depth_format{}; int n = 0; uint64_t rt_serial = 0; VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT; };
static bool topology(int prim, VkPrimitiveTopology& t) { return t = (VkPrimitiveTopology)prim, prim != 9; }
static int topology_class(VkPrimitiveTopology t) { return (int)t; }
static struct { bool eds3_blend = 0, eds3_polygon = 0, eds3_clamp = 0, eds3_a2c = 0; } dev;
static thread_local int pipe_fast_mode = 1;
static std::atomic<uint32_t> pr_epoch{0};
static std::atomic<bool> pr_sweep_req{false};
static std::map<uint64_t, std::unique_ptr<PipeEntry>> pipelines;   // (the render thread's; one let go is freed: a pointer to it is another's or nobody's)
static int64_t finds;
static uint64_t pipe_key_of(const Program& p, const NvnState& s, const Targets& at, int topo) {
    uint64_t h = (uint64_t)(uintptr_t)&p;
    for (uint64_t v : {s.blend_words, (uint64_t)topo, (uint64_t)at.n, (uint64_t)at.color_format[0], (uint64_t)at.depth_format}) h = (h ^ v) * 0x9E3779B97F4A7C15ull, h ^= h >> 31;
    return h | 1;
}
namespace pipe_fast {
struct Way { int valid = 0; PipeEntry* pe = nullptr; uint64_t key = 0; };
template <class T> struct StateT { Way l1[8][2]; std::map<uint64_t, T*> mine; };
static uint8_t make_eds_mask(bool, bool, bool, bool) { return 0; }
static PipeEntry* lookup(StateT<PipeEntry>& st, const Program& p, const NvnState& s, const Targets& at, int tc, uint8_t) {
    const uint64_t k = pipe_key_of(p, s, at, tc);
    for (auto& w : st.l1[k >> 20 & 7]) if (w.valid && w.key == k) return w.pe;
    return nullptr;
}
static uint64_t compute_pipeline_key(StateT<PipeEntry>&, const Program& p, const NvnState& s, const Targets& at, int tc, uint8_t, uint16_t*, uint32_t*) { return pipe_key_of(p, s, at, tc); }
static void store(StateT<PipeEntry>& st, PipeEntry* pe, const Program& p, const NvnState& s, const Targets& at, int tc, uint8_t, uint16_t, uint32_t) {
    const uint64_t k = pipe_key_of(p, s, at, tc);
    st.l1[k >> 20 & 7][k & 1] = {1, pe, k};
}
}
TLS_OBJECT(pipe_fast_tls, pipe_fast::StateT<PipeEntry>)
static PipeEntry* graphics_pipeline(const Program& p, const NvnState& s, const Targets& at, VkPrimitiveTopology topo, const uint8_t*) {
    finds++;
    if (pr_sweep_req.exchange(false)) { pipelines.clear(); pr_epoch++; }
    auto& e = pipelines[pipe_key_of(p, s, at, (int)topo)];
    if (!e) e = std::make_unique<PipeEntry>(), e->key = pipe_key_of(p, s, at, (int)topo);
    return e.get();
}
'''
RULES_MAIN = r'''
#include "prog_memo.h"
#include <thread>
#include "ahead.h"
namespace ahead = mkwvk::ahead;
bool ahead_able(); void ahead_walk_begins(); void ahead_prepare(const NvnState&, int, uint32_t, const uint8_t*, uint32_t); void ahead_say(double); void ahead_helper_did(int64_t, int64_t, int64_t, int64_t);
// (draw_runs.h's places: tests/test_draw_runs.py. Asked for each program under other targets, once)
static std::atomic<uint64_t> places_asked{0};
static uint64_t run_targets_key(const nvn_p_set_rt& rt) { return (uint64_t)(uintptr_t)rt.color[0] * 31 + (uint64_t)(uintptr_t)rt.depth; }
static uint64_t run_place_key(uint64_t serial, uint64_t targets) { return (serial * 0x9E3779B97F4A7C15ull ^ targets) | 1; }
static void run_place_ask(uint64_t key, int ways) { if ((key & 1) && ways == 2) places_asked.fetch_add(1, std::memory_order_relaxed); }
#include "ahead_draw.h"
static int test(int argc, char** argv);
int main(int argc, char** argv) { setvbuf(stdout, nullptr, _IONBF, 0); _Exit(test(argc, argv)); }
static int test(int argc, char** argv) {
    const long steps = argc > 1 ? atol(argv[1]) : 400000;
    std::mt19937 r(11);
    const auto n = [&](int k) { return (int)(r() % (unsigned)k); };
    const auto reg = [&](int id) {
        Slot& s = slots[id];
        s.ok = n(20) != 0, s.t.target = n(3) ? 2 : n(9), s.t.d.format = n(8) ? VK_FORMAT_FLOATS : 1 + n(20);
        s.has_view = n(5) == 0, s.v.set_format = n(2), s.v.format = n(4) ? VK_FORMAT_FLOATS : 1 + n(20);
        s.version++, reg_gen++;
    };
    const auto id = [&] { return n(8) == 0 ? 65536 + n(40) : 1 + n(60); };
    for (int i = 0; i < 61; i++) reg(i), reg(65536 + i);
    for (uint64_t a = 0; a < 40; a++) for (int o = 0; o < 64; o += 8) memory_[0x1000 * (a + 1) + o] = n(5) ? (uint32_t)id() : 0;
    for (int p = 1; p <= 40; p++) {
        Shape& sh = shapes[(uint64_t)p];
        for (int i = 0, stages = 1 + n(2); i < stages; i++) {
            Stage st;
            st.nvn_stage = i;
            for (int k = 0, nt = p % 5 == 0 ? 0 : n(4); k < nt; k++) {
                Shader::TextureDescriptor d;
                d.type = (Shader::TextureType)n(9), d.is_depth = n(3) == 0, d.is_integer = n(3) == 0, d.type_fixed = n(2);
                d.cbuf_index = p % 7 == 0 && n(2) ? 3 : 2, d.cbuf_offset = d.cbuf_index == 2 ? 0x20 + 8 * n(6) : 8 * n(6);   // (every seventh program: from the game's memory)
                st.info.texture_descriptors.push_back(d);
            }
            sh.stages.push_back(st);
        }
    }
    // ---- the helper, in step: it prepares a draw when it is told to
    static std::atomic<int> want{0}, did{0};
    static NvnState H;
    static int prim = 3;
    static const uint8_t stream[8] = {};
    static uint32_t job = 0;
    std::thread helper([] {
        for (int last = 0;;) {
            while (want.load(std::memory_order_acquire) == last) std::this_thread::yield();
            last = want.load();
            if (last < 0) return;
            ahead_walk_begins();
            ahead_prepare(H, prim, 1, stream, job);
            did.store(last, std::memory_order_release);
        }
    });
    helper.detach();
    static nvn_tex targets_of[4];
    int formats[4] = {VK_FORMAT_FLOATS, VK_FORMAT_R8_UINT, VK_FORMAT_FLOATS, VK_FORMAT_R16_UINT}, rt = 0;
    const auto bind = [&](uint64_t& to, uint64_t v, int stage) { if (to != v) to = v, S.bind_gen++, S.tex_gen[stage] = S.bind_gen; };
    const auto set_prog = [&](int p) { if (S.prog.serial != (uint64_t)p) S.prog = {0x50, (uint32_t)shapes[p].stages.size(), {{(uint64_t)p * 256, 1}}, (uint64_t)p}, S.bind_gen++, prog_gen++; };
    const auto set_rt = [&](int k) { rt = k, S.rt = {}, S.rt.n = 1, S.rt.color[0] = &targets_of[k], S.rt_serial++; };
    const auto late = [&](int k) {   // (what may change between the helper's look and the draw)
        switch (k) {
        case 0: reg(id()); break;
        case 1: tonemap_now = !tonemap_now; break;
        case 2: pr_sweep_req = true; break;
        case 3: pipelines.clear(), pr_epoch++; break;
        case 4: formats[rt] = formats[rt] == VK_FORMAT_FLOATS ? VK_FORMAT_R8_UINT : VK_FORMAT_FLOATS, S.rt_serial++; break;   // (the same words, another texture behind them)
        }
    };
    set_prog(3), set_rt(0);
    int64_t took_p = 0, took_e = 0;
    for (long step = 0; step < steps; step++) {
        for (int k = n(3); k > 0; k--) {
            const int st = n(2);
            switch (n(12)) {
            case 0: case 1: case 2: bind(S.tex[st][n(6)], n(9) ? id() : 0, st); break;
            case 3: S.ubo[st][n(3)] = {0x1000ull * (1 + n(40)), 64}, S.bind_gen++, ubo_gens[st] = S.bind_gen; break;
            case 4: case 5: set_prog(1 + (n(4) ? n(12) : n(40))); break;
            case 6: { const uint32_t v = n(2); int i = n(3); if (S.vattr[i] != v) S.vattr[i] = v, prog_gen++; if (n(3) == 0 && S.nvattr != (i & 3)) S.nvattr = i & 3, prog_gen++; break; }
            case 7: set_rt(n(4)); break;
            case 8: S.blend_words = n(3); break;
            case 9: prim = n(20) ? 3 + n(3) : 9; break;
            case 10: if (n(3) == 0) memory_[0x1000 * (1 + n(40)) + 8 * n(8)] = id(), ub_gen++; break;
            default: if (n(30) == 0) late(n(5));
            }
        }
        job++;
        ah::desk.asked = job;
        H = S;
        want.store((int)step + 1, std::memory_order_release);
        while (did.load(std::memory_order_acquire) != (int)step + 1) std::this_thread::yield();
        if (n(12) == 0) late(n(5));
        // ---- draw()
        Targets at;
        at.n = 1, at.color_format[0] = (VkFormat)formats[rt], at.rt_serial = S.rt_serial;
        uint8_t types[8]{};
        types[0] = formats[rt] != VK_FORMAT_FLOATS;
        ahead_op = n(30) ? stream : stream + 1, ahead_draw_n = 1;   // (now and then a draw the helper has nothing of)
        const int64_t p0 = ah::st.taken_programs, e0 = ah::st.taken_pipelines;
        const Program* got = ahead_program(S, ProgramKind::Graphics, types, at);
        if (ah::st.taken_programs != p0) {
            took_p++;
            uint64_t t; memcpy(&t, types, 8);
            if (!got || !got->ready || got->t_serial != S.prog.serial || got->t_types != t || got->t_tonemap != tonemap_now || got->t_nvattr != S.nvattr || memcmp(got->t_vattr, S.vattr, sizeof S.vattr) || !still_valid(S, *got))
                return printf("step %ld: a program that is not the bound one's, or not for these textures (made %d, serial %d, types %d, tone %d, inputs %d, textures %d)\n", step, got && got->ready, got->t_serial == S.prog.serial,
                              got->t_types == t, got->t_tonemap == tonemap_now, got->t_nvattr == S.nvattr && !memcmp(got->t_vattr, S.vattr, sizeof S.vattr), still_valid(S, *got)), 1;
        }
        VkPrimitiveTopology topo;
        if (!topology(prim, topo)) continue;
        if (n(40) == 0) late(2 + n(2));   // (between the two)
        const Program& drawn = n(60) ? *got : *all[(size_t)n((int)all.size())];   // (now and then not the one that was looked up)
        PipeEntry* pe = ahead_pipeline(drawn, S, at, topo, types);
        took_e += ah::st.taken_pipelines != e0;
        const auto it = pipelines.find(pipe_key_of(drawn, S, at, (int)topo));
        if (it == pipelines.end() || it->second.get() != pe) return printf("step %ld: a pipeline that is not its own\n", step), 1;
    }
    if (ah::programs_proof.wrong || ah::pipelines_proof.wrong) return printf("the check found %d and %d wrong\n", ah::programs_proof.wrong, ah::pipelines_proof.wrong), 1;
    quiet = false;
    ahead_helper_did(1, 0, 1, 0), ahead_say((double)steps);
    quiet = true;
    printf("%ld draws: %lld programs and %lld pipelines taken\n", steps, (long long)took_p, (long long)took_e);
    if (took_p < steps / 3 || took_e < steps / 4) return 2;
    // ---- a helper that is wrong: found out, and not asked again after the third time
    for (int bad = 0, k = 0; bad < 3; k++) {
        if (k > 1000) return 3;
        job++, ah::desk.asked = job;
        const Program* const right = program_for(S, ProgramKind::Graphics, types_of(formats[rt]));
        Targets at;
        at.n = 1, at.color_format[0] = (VkFormat)formats[rt], at.rt_serial = S.rt_serial;
        ahead::Packet& pk = ah::desk.open(1);
        pk.program = all[(size_t)(right->variant + 1) % all.size()].get(), pk.pipeline = nullptr, pk.reg = reg_gen, pk.targets = ah::targets_sign(1, at.samples, at.color_format, at.depth_format);
        pk.pipes = pr_epoch, pk.tonemap = tonemap_now;
        ahead::Desk::put(pk, stream, job);
        ah::programs_proof.turn = ahead::Proof::kOneIn - 1;   // (one that is compared)
        ahead_op = stream;
        if (ahead_program(S, ProgramKind::Graphics, types_of(formats[rt]), at) == pk.program) return 4;
        bad = ah::programs_proof.wrong;
    }
    if (!ah::programs_proof.off()) return 5;
    const int64_t before = ah::st.taken_programs;
    for (int k = 0; k < 500; k++) {
        Targets at;
        at.n = 1, at.color_format[0] = (VkFormat)formats[rt], at.rt_serial = S.rt_serial;
        ahead_program(S, ProgramKind::Graphics, types_of(formats[rt]), at);
    }
    if (ah::st.taken_programs != before) return 6;
    puts("OK");
    return 0;
}
'''
RULES_BROKEN = {
    "the textures registered since": ("k->reg != registrations_generation() || ", ""),
    "the targets' formats": ("k->targets != ah::sign_now || ", ""),
    "the tone mapper": ("k->tonemap != (uint8_t)scene_tonemap_on() || ", ""),
    "pipelines let go": ("k->pipes != pr_epoch.load(std::memory_order_acquire) || ", ""),
    "the helper's pipelines let go": ("        pf.mine.clear();\n", ""),
    "a sweep asked for": (" || pr_sweep_req.load(std::memory_order_relaxed)", ""),
    "a program chosen by the game's memory": ("e.answers->any || e.answers->buf_mask || e.answers->skip", "false"),
    "which variant": ("if (!memo_answers_hold(s, *e.p, *e.answers, reg)) continue;", ""),
    "another variant that holds as well": ("k->program == p || holds_too(s, *static_cast<const Program*>(k->program), p)", "k->program == p"),
    "a letter from before the tone mapper": ("if (l.tonemap == H.programs.tonemap) keep_program", "keep_program"),
    "another draw's program": (" || ah::now_program != &p", ""),
}


def compile_run(cxx, src, exe, includes, *args, flags=()):
    b = subprocess.run([cxx, "-std=c++20", "-O1", "-w", "-pthread", *flags, *[x for i in includes for x in ("-I", str(i))], str(src), "-o", str(exe)], capture_output=True, text=True)
    if b.returncode:
        raise SystemExit("FAIL: %s does not build\n%s" % (src.name, b.stderr[:4000]))
    return subprocess.run([str(exe), *args], capture_output=True, text=True, timeout=300)


def desk(cxx, d):
    src = ROOT / "tests/draw_ahead_desk_test.cpp"
    r = compile_run(cxx, src, d / "desk", [ROOT / "gpu/vk"], "70000")
    print(r.stdout.strip())
    assert r.returncode == 0, "the hand-over: " + r.stderr
    try:
        r = compile_run(cxx, src, d / "desk_t", [ROOT / "gpu/vk"], "3000", flags=("-fsanitize=thread", "-g"))
    except SystemExit:
        print("(no thread sanitizer here)")
    else:
        assert "WARNING: ThreadSanitizer" not in r.stderr and r.returncode in (0, 2), "a race in the hand-over:\n" + r.stderr[:3000]
    head = (ROOT / "gpu/vk/ahead.h").read_text(encoding="utf-8")
    broken = {
        "an earlier job's packet": (" | (uint64_t)(job & 0xFFFF) << 48", ""),
        "a packet not whole": ("return k.key.load(std::memory_order_acquire) == key_of(op, asked.load(std::memory_order_relaxed)) ? &k : nullptr;", "return &k;"),
        "how far ahead": ("if (n - over_there <= kLead) return kReady;", "return kReady;"),
        "a job not waited for": ("while (done.load(std::memory_order_acquire) != job) rest();", ""),
        "a job called off": ("        return claimed.compare_exchange_strong(before, job, std::memory_order_acq_rel);\n", "        return claimed.store(job), true;\n"),
    }
    for what, (old, new) in broken.items():
        assert head.count(old) == 1, what
        (d / "b").mkdir(exist_ok=True)
        (d / "b" / "ahead.h").write_text(head.replace(old, new), encoding="utf-8")
        shutil.copyfile(src, d / "b" / "t.cpp")
        try:
            bad = compile_run(cxx, d / "b" / "t.cpp", d / "b" / "t", [d / "b"], "40000").returncode != 0
        except subprocess.TimeoutExpired:
            bad = True
        assert bad, "not caught: " + what
    return len(broken)


def walk(cxx, d):
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    state = (ROOT / "gpu/vk/vk_state.h").read_text(encoding="utf-8")
    body = block(replay, "\nvoid replay(VkCommandBuffer& cmd, NvnState& s, const uint8_t* p, const uint8_t* end = nullptr) {")
    cases = [between(body, "        case NOP_SET_RT:", "        case NOP_VIEWPORTS: {"), between(body, "        case NOP_BIND_PROGRAM: {", "        case NOP_BIND_VBUF: {"),
             between(body, "        case NOP_BIND_TEX: case NOP_BIND_SAMP: case NOP_BIND_IMG: {", "        case NOP_STENCIL: {"), between(body, "        case NOP_DEPTH_CLAMP:", "        case NOP_RENDER_ENABLE:")]
    payload = "\n".join([block(replay, "[[gnu::noinline, gnu::cold]] void payload_short("), "template <class T>\n" + block(replay, "T payload(const uint8_t* a, uint32_t bytes) {"),
                         "template <class T>\n" + block(replay, "[[gnu::always_inline]] inline void payload_head("), "template <class E>\n" + block(replay, "[[gnu::always_inline]] inline void payload_array("),
                         block(replay, "[[gnu::always_inline]] inline void payload_bufs("), block(replay, "[[gnu::always_inline]] inline void payload_handles(")])
    code = WALK.replace("%STATE%", block(state, "struct NvnState {") + ";").replace("%PAYLOAD%", payload).replace("%HANDLES%", block(replay, "bool handles_unchanged(")).replace("%REAL%", "\n".join(cases))
    head = (ROOT / "gpu/vk/ahead_walk.h").read_text(encoding="utf-8")
    (d / "w").mkdir()

    def run(text):
        (d / "w" / "ahead_walk.h").write_text(text, encoding="utf-8")
        (d / "w" / "t.cpp").write_text(code, encoding="utf-8")
        return compile_run(cxx, d / "w" / "t.cpp", d / "w" / "t", [d / "w", ROOT / "gpu/render", ROOT / "gpu/vk", ROOT / "host"])

    r = run(head)
    assert r.returncode == 0 and r.stdout == "OK\n", "the helper's state: " + r.stderr + r.stdout
    for what, (old, new) in WALK_BROKEN.items():
        assert head.count(old) == 1, what
        assert run(head.replace(old, new)).returncode, "not caught: " + what
    return len(WALK_BROKEN)


def rules(cxx, d):
    pre = {}
    # (test_prog_memo.py's world, with targets and a state's blending beside it)
    source = Path(memo.__file__).read_text(encoding="utf-8")
    assert "pre = PRE.replace" in source
    sh, dr, tm, si = ((ROOT / x).read_text(encoding="utf-8") for x in ("gpu/vk/vk_shader.cpp", "gpu/vk/vk_draw.cpp", "gpu/vk/tex_desc_memo.h", "gpu/vk/eden/shader_recompiler/shader_info.h"))
    enums = "".join(between(si, "enum class %s" % e, "};") + "};\n" for e in ("TextureType : u32 {", "ImageFormat : u32 {"))
    c2 = block(tm, "[[gnu::always_inline]] inline uint32_t c2_read_word(") + "\n" + block(tm, "[[gnu::always_inline]] inline bool c2_can_read(")
    rule = "\n".join(block(sh, m) for m in (
        "uint32_t descriptor_handle(const NvnState& s, const Stage& st, const Shader::TextureDescriptor& d) {", "uint32_t descriptor_handle(const NvnState& s, const Stage& st, const Shader::ImageDescriptor& d) {",
        "uint8_t texture_answer(uint32_t handle) {", "uint32_t answer_handle(", "uint8_t answer_of(uint32_t handle, bool image) {", "uint8_t canonical_answer(", "bool still_valid(const NvnState& s, const Program& p) {"))
    text = memo.PRE.replace("ENUMS", enums).replace("\nC2\n", "\n" + c2 + "\n").replace("HANDLE_IS_INTEGER", block(sh, "bool handle_is_integer(uint32_t handle) {")).replace("STILL_VALID", rule)
    text = text.replace("HANDLE_OF", "template <class D>\n" + block(dr, "uint32_t handle_of(const NvnState& s, const Stage& st, const D& d, uint32_t k) {"))
    for old, new in (("struct nvn_view { bool set_format; int format; };", ""), ("struct nvn_desc { int format; };", ""), ("struct nvn_tex { nvn_desc d; int target; };", ""),
                     (" uint64_t bind_gen = 1,", " uint64_t blend_words = 0, rt_serial = 1; nvn_p_set_rt rt{}; uint64_t bind_gen = 1,"), ("struct NvnState { Prog prog{};", TARGETS + "struct NvnState { Prog prog{};"),
                     ("struct Program { std::atomic<bool> ready{false};", "struct Program { bool fallback = false; std::atomic<bool> ready{false};")):
        if text.count(old) != 1:   # (the fields are on a line of their own there)
            old = old.strip()
        assert text.count(old) == 1, old
        text = text.replace(old, new)
    text = re.sub(r"static const Program\* program_for\(", "static const uint8_t* types_of(int f) { static uint8_t t[2][8] = {{0}, {1}}; return t[f != VK_FORMAT_FLOATS]; }\nstatic const Program* program_for(", text)
    head = (ROOT / "gpu/vk/ahead_draw.h").read_text(encoding="utf-8")
    (d / "r").mkdir()

    def run(h, steps):
        (d / "r" / "ahead_draw.h").write_text(h, encoding="utf-8")
        shutil.copyfile(ROOT / "gpu/vk/prog_memo.h", d / "r" / "prog_memo.h")
        (d / "r" / "t.cpp").write_text(text + RULES + RULES_MAIN, encoding="utf-8")
        return compile_run(cxx, d / "r" / "t.cpp", d / "r" / "t", [d / "r", ROOT / "gpu/vk"], str(steps))

    r = run(head, 400000)
    print(r.stdout.strip())
    assert r.returncode == 0 and r.stdout.endswith("OK\n"), "the packets (%d): %s" % (r.returncode, r.stderr)
    for what, (old, new) in RULES_BROKEN.items():
        assert head.count(old) == 1, what
        assert run(head.replace(old, new), 200000).returncode, "not caught: " + what
    return len(RULES_BROKEN)


TARGETS = ("struct nvn_desc { int format; }; struct nvn_tex { nvn_desc d; int target; }; struct nvn_view { bool set_format; int format; uint64_t pad; };\n"
           "struct nvn_p_set_rt { int32_t n; const nvn_tex* color[8]; nvn_view cview[8]; uint8_t has_cview[8]; const nvn_tex* depth; nvn_view dview; uint8_t has_dview; };\n")


def wiring():
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    whole = block(draw, "\nvoid draw(VkCommandBuffer cmd, NvnState& s, const DrawArgs& d) {")
    assert "cp = ahead_program(s, d.mesh ? ProgramKind::Mesh : ProgramKind::Graphics, types, at);" in whole and "pe = ahead_pipeline(p, s, at, topo, types);" in whole
    assert "program_for_fast(" not in whole and "graphics_pipeline(" not in whole
    body = block(replay, "\nvoid replay(VkCommandBuffer& cmd, NvnState& s, const uint8_t* p, const uint8_t* end = nullptr) {")
    for op in ("NOP_DRAW", "NOP_DRAW_IDX"):   # (the two the helper counts, each before anything may leave the draw out)
        case = between(body, "        case %s: {" % op, "            break;\n        }")
        assert case.index("const AheadDraw ahead(p);") < case.index("if (s.render_enabled && !s.raster_discard) {"), op
    assert body.count("const AheadDraw ahead(p);") == 2
    run = block(replay, "bool run_submit(")
    assert run.index("const AheadRun ahead(*cur_state, handles, n, cb, p);") < run.index("stop = replay_handle(") < run.index("    if (stop) {\n        QueueRun& q")
    main = block(replay, "void ahead_main() {")
    order = [main.index(x) for x in ("desk.asleep.store(1, std::memory_order_seq_cst);", "if (desk.asked.load(std::memory_order_seq_cst) == seen) {", "if (!desk.claim(seen)) continue;", "ahead_walk_begins();", "desk.finish(seen);")]
    assert order == sorted(order)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    wiring()
    with tempfile.TemporaryDirectory(prefix="draw-ahead-") as d:
        n = walk(a.cxx, Path(d)) + rules(a.cxx, Path(d)) + desk(a.cxx, Path(d))
    print("PASS: draws prepared ahead, and %d broken variants caught" % n)


if __name__ == "__main__":
    main()
