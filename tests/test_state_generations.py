#!/usr/bin/env python3
"""The state's generations (Longshot Trinity v0.8.75, from PC Longshot 4.3's #4274): vk_replay.cpp's state commands, cut from the
source, run on random records, whole and cut short. The state after each has to be what the records say (their handlers written out
here at length, as v0.8.74 had them); while state_dyn_gen stands still nothing vk_draw.cpp's dyn_pack reads may have changed, and
while state_prog_vattr_gen does, neither the program nor the vertex attributes. And dynamic_state_kept asks all it needs to."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import between, block  # noqa: E402

CPP = r'''
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include "vk_state.h"
using namespace mkwvk;
static bool env_on(const char*) { return false; }
static void logf(const char*, ...) {}
static void log_stage_bind(uint32_t, int) {}
struct FakeHost { void gpu_read(uint64_t, void*, uint64_t) {} } fake_host, *host = &fake_host;
static bool buf_unchanged(int s0, int i0, uint64_t a0, uint64_t z0, int s1, int i1, uint64_t a1, uint64_t z1) { return s0 == s1 && i0 == i1 && a0 == a1 && z0 == z1; }
static bool handles_unchanged(const uint64_t* to, const uint64_t* h, int n) { return n <= 0 || !memcmp(to, h, (size_t)n * 8); }
constexpr size_t kDynGen = 8, kProgGen = 9, kSideGens = 10;
static uint64_t gens[kSideGens];
static uint64_t* ubo_gen_for(const NvnState&) { return gens; }
HELPERS
struct H { uint32_t op, size; };
static void now(NvnState& s, H h, const uint8_t* a, uint32_t avail) {
    switch (h.op) {
CASES
    }
}
/// The same as the records' types say it, the whole of each copied out first (what is not there reads as zeros)
template <class T> static T whole(const uint8_t* a, uint32_t avail) { T v; memset(&v, 0, sizeof v); memcpy(&v, a, std::min<size_t>(sizeof v, avail)); return v; }
static void then(NvnState& s, H h, const uint8_t* a, uint32_t avail) {
    switch (h.op) {
    case NOP_SET_RT: s.rt = whole<nvn_p_set_rt>(a, avail), s.rt_serial++; break;
    case NOP_VIEWPORTS: { auto v = whole<nvn_p_viewports>(a, avail); for (int i = 0; i < v.n && v.first + i < 16; i++) memcpy(s.viewport[v.first + i], v.v[i], 16); break; }
    case NOP_SCISSOR: { auto c = whole<nvn_p_scissor>(a, avail); s.scissor[0] = c.x, s.scissor[1] = c.y, s.scissor[2] = c.w, s.scissor[3] = c.h; break; }
    case NOP_DEPTH_RANGE: { auto d = whole<nvn_p_depth_range>(a, avail); s.depth_near = d.n, s.depth_far = d.f; break; }
    case NOP_BIND_PROGRAM: { auto b = whole<nvn_p_bind_program>(a, avail); const bool same = b.prog && s.has_prog ? !memcmp(&s.prog, b.prog, sizeof s.prog) : !b.prog && !s.has_prog;
        if (!same) s.bind_gen++; if (b.prog) s.prog = *b.prog; s.has_prog = b.prog && b.prog->nstage > 0; break; }
    case NOP_BIND_STATE: { auto b = whole<nvn_p_bind_state>(a, avail);
        switch (b.kind) { case 0: { nvn_blend_st st; memcpy(&st, b.bytes, sizeof st); s.blend[st.target & 7] = st; break; }
        case 1: memcpy(&s.color, b.bytes, sizeof s.color); break; case 2: memcpy(&s.chmask, b.bytes, sizeof s.chmask); break; case 3: memcpy(&s.ms, b.bytes, sizeof s.ms); break;
        case 4: memcpy(&s.poly, b.bytes, sizeof s.poly); break; case 5: memcpy(&s.ds, b.bytes, sizeof s.ds); break; } break; }
    case NOP_BIND_VATTR: { auto v = whole<nvn_p_bind_vattr>(a, avail); memset(s.vattr, 0, sizeof s.vattr); for (int i = 0; i < v.n && i < 16; i++) s.vattr[i] = v.st[i]; s.nvattr = std::min(v.n, 16); break; }
    case NOP_BIND_VSTREAM: { auto v = whole<nvn_p_bind_vstream>(a, avail); for (int i = 0; i < v.n && i < 16; i++) s.vstream[i] = v.st[i]; break; }
    case NOP_BIND_VBUF: { auto v = whole<nvn_p_bind_vbuf>(a, avail); for (int i = 0; i < v.n && v.first + i < 16; i++) s.vbuf[v.first + i] = v.r[i]; break; }
    case NOP_BIND_BUFS: { auto b = whole<nvn_p_bind_bufs>(a, avail); for (int i = 0; i < b.n && i < 16; i++) { const int x = b.first + i; if (b.stage < 0 || b.stage >= kNvnStages || x < 0 || x >= 16) continue;
        nvn_p_bind_buf& u = (b.ssbo ? s.ssbo : s.ubo)[b.stage][x]; if (!buf_unchanged(u.stage, u.index, u.addr, u.size, b.stage, x, b.r[i].address, b.r[i].size)) { s.bind_gen++; if (b.ssbo) s.ssbo_gen[b.stage] = s.bind_gen; }
        u.stage = b.stage, u.index = x, u.addr = b.r[i].address, u.size = b.r[i].size; } break; }
    case NOP_BIND_UBO: case NOP_BIND_SSBO: { auto b = whole<nvn_p_bind_buf>(a, avail); if (b.stage >= 0 && b.stage < kNvnStages && b.index >= 0 && b.index < 16) { nvn_p_bind_buf& u = (h.op == NOP_BIND_UBO ? s.ubo : s.ssbo)[b.stage][b.index];
        if (!buf_unchanged(u.stage, u.index, u.addr, u.size, b.stage, b.index, b.addr, b.size)) { s.bind_gen++; if (h.op == NOP_BIND_SSBO) s.ssbo_gen[b.stage] = s.bind_gen; } u = b; } break; }
    case NOP_BIND_TEX: case NOP_BIND_SAMP: case NOP_BIND_IMG: { auto b = whole<nvn_p_bind_handles>(a, avail); if (b.stage < 0 || b.stage >= kNvnStages || b.first < 0) break;
        uint64_t* to = h.op == NOP_BIND_TEX ? s.tex[b.stage] : h.op == NOP_BIND_SAMP ? s.samp[b.stage] : s.img[b.stage]; const int lim = h.op == NOP_BIND_IMG ? 32 : 128; int n = 0; while (n < b.n && b.first + n < lim) n++;
        if (!handles_unchanged(to + b.first, b.h, n)) s.bind_gen++, s.tex_gen[b.stage] = s.bind_gen; for (int k = 0; k < n; k++) to[b.first + k] = b.h[k]; break; }
    case NOP_STENCIL: { auto t = whole<nvn_p_stencil>(a, avail); for (int f = 0; f < 2; f++) { if (!(t.face & (1 << f))) continue; if (t.which == 0) s.stencil_value_mask[f] = (uint32_t)t.value_mask; else if (t.which == 1) s.stencil_mask[f] = (uint32_t)t.mask; else s.stencil_ref[f] = (uint32_t)t.ref; } break; }
    case NOP_POLY_OFFSET: { auto o = whole<nvn_p_poly_offset>(a, avail); s.poly_offset[0] = o.factor, s.poly_offset[1] = o.units, s.poly_offset[2] = o.clamp; break; }
    case NOP_BLEND_COLOR: { auto c = whole<nvn_p_blend_color>(a, avail); memcpy(s.blend_color, c.rgba, 16); break; }
    case NOP_PRIMITIVE_RESTART: { auto r = whole<nvn_p_restart>(a, avail); s.restart = r.enable != 0, s.restart_index = (uint32_t)r.index; break; }
    case NOP_DEPTH_CLAMP: s.depth_clamp = whole<nvn_p_flag>(a, avail).value != 0; break;
    case NOP_RASTER_DISCARD: s.raster_discard = whole<nvn_p_flag>(a, avail).value != 0; break;
    }
}
/// All of the state dyn_pack reads, and what a program is picked by
static void dyn_of(const NvnState& s, unsigned char* o) {
    size_t n = 0;
    const auto put = [&](const void* p, size_t k) { memcpy(o + n, p, k), n += k; };
    put(s.viewport[0], 16), put(&s.depth_near, 4), put(&s.depth_far, 4), put(s.blend_color, 16), put(s.poly_offset, 12), put(s.scissor, 16);
    put(s.stencil_ref, 8), put(s.stencil_value_mask, 8), put(s.stencil_mask, 8), put(&s.color, sizeof s.color), put(&s.chmask, 4);
    put(&s.restart, 1), put(&s.raster_discard, 1), put(&s.depth_clamp, 1), put(&s.ms, sizeof s.ms), put(&s.poly, sizeof s.poly), put(&s.ds, sizeof s.ds), put(s.blend, sizeof s.blend);
}
static void prog_of(const NvnState& s, unsigned char* o) { memcpy(o, &s.prog, sizeof s.prog), memcpy(o + sizeof s.prog, s.vattr, 64), memcpy(o + sizeof s.prog + 64, &s.nvattr, 4), o[sizeof s.prog + 68] = s.has_prog; }
int main() {
    std::mt19937 r(5);
    const auto n = [&](int k) { return (int)(r() % (unsigned)k); };
    static const uint32_t ops[] = {NOP_SET_RT, NOP_VIEWPORTS, NOP_SCISSOR, NOP_DEPTH_RANGE, NOP_BIND_PROGRAM, NOP_BIND_STATE, NOP_BIND_STATE, NOP_BIND_STATE, NOP_BIND_VATTR, NOP_BIND_VSTREAM, NOP_BIND_VBUF,
        NOP_BIND_BUFS, NOP_BIND_UBO, NOP_BIND_SSBO, NOP_BIND_TEX, NOP_BIND_SAMP, NOP_BIND_IMG, NOP_STENCIL, NOP_POLY_OFFSET, NOP_BLEND_COLOR, NOP_PRIMITIVE_RESTART, NOP_DEPTH_CLAMP, NOP_RASTER_DISCARD};
    static nvn_prog progs[4];
    for (int i = 0; i < 4; i++) memset(&progs[i], 0, sizeof progs[i]), progs[i].magic = 1, progs[i].nstage = (uint32_t)i, progs[i].serial = (uint64_t)i;
    auto a0 = std::make_unique<NvnState>(), b0 = std::make_unique<NvnState>();
    NvnState &x = *a0, &y = *b0;
    memset((void*)&x, 0, sizeof x), memset((void*)&y, 0, sizeof y);
    unsigned char d0[512]{}, d1[512]{}, p0[512]{}, p1[512]{};
    dyn_of(x, d0), prog_of(x, p0);
    long same_dyn = 0, same_prog = 0;
    constexpr int kSteps = 3000000;
    for (int step = 0; step < kSteps; step++) {
        alignas(16) uint8_t rec[1024]{};
        const uint32_t op = ops[n(std::size(ops))];
        int32_t w[256];
        for (int32_t& v : w) v = n(3);   // (few values: many of what is set was so before)
        memcpy(rec, w, sizeof w);
        uint32_t size = 512;
        switch (op) {
        case NOP_VIEWPORTS: w[0] = n(3), w[1] = n(4), size = sizeof(nvn_p_viewports); break;
        case NOP_BIND_VATTR: w[0] = 0, w[1] = n(20) - 1, size = sizeof(nvn_p_bind_vattr); break;
        case NOP_BIND_VSTREAM: w[0] = 0, w[1] = n(18), size = sizeof(nvn_p_bind_vstream); break;
        case NOP_BIND_VBUF: w[0] = n(17), w[1] = n(17), size = sizeof(nvn_p_bind_vbuf); break;
        case NOP_BIND_BUFS: w[0] = n(2), w[1] = n(10) - 1, w[2] = n(18) - 1, w[3] = n(18), size = sizeof(nvn_p_bind_bufs); break;
        case NOP_BIND_TEX: case NOP_BIND_SAMP: case NOP_BIND_IMG: w[0] = n(10) - 1, w[1] = n(4) ? n(6) : n(130) - 1, w[2] = n(33), size = sizeof(nvn_p_bind_handles); break;
        case NOP_BIND_STATE: size = sizeof(nvn_p_bind_state); break;
        case NOP_STENCIL: size = sizeof(nvn_p_stencil); break;
        }
        memcpy(rec, w, sizeof w);
        if (op == NOP_BIND_PROGRAM) { nvn_p_bind_program b{}; b.prog = n(5) ? &progs[n(4)] : nullptr; memcpy(rec, &b, sizeof b), size = sizeof b; }
        if (op == NOP_BIND_STATE) { nvn_p_bind_state b; memcpy(&b, rec, sizeof b); b.kind = n(7); memcpy(rec, &b, sizeof b); }
        if (op == NOP_SET_RT) { nvn_p_set_rt b; memset(&b, 0, sizeof b); b.n = n(3); memcpy(rec, &b, sizeof b), size = sizeof b; }
        if (n(4) == 0 && op != NOP_BIND_PROGRAM && op != NOP_SET_RT) size = (uint32_t)n((int)size + 1) & ~3u;   // (a record cut short)
        auto exact = std::make_unique<uint8_t[]>(size ? size : 1);   // (nothing past it may be read: ASan)
        memcpy(exact.get(), rec, size);
        const uint64_t dg = gens[kDynGen], pg = gens[kProgGen];
        now(x, {op, size + 8}, exact.get(), size), then(y, {op, size + 8}, exact.get(), size);
        if (memcmp((const void*)&x, (const void*)&y, sizeof x)) return printf("step %d: op %u (%u bytes): the state is not the records'\n", step, op, size), 1;
        dyn_of(x, d1), prog_of(x, p1);
        if (gens[kDynGen] == dg) { same_dyn++; if (memcmp(d0, d1, sizeof d0)) return printf("step %d: op %u changed the dynamic state, its generation stands\n", step, op), 1; }
        if (gens[kProgGen] == pg) { same_prog++; if (memcmp(p0, p1, sizeof p0)) return printf("step %d: op %u changed the program or its inputs, their generation stands\n", step, op), 1; }
        memcpy(d0, d1, sizeof d0), memcpy(p0, p1, sizeof p0);
    }
    printf("%d records: the state as they say; the dynamic state's generation stood at %.0f%% of them, the program's at %.0f%%\n", kSteps, 100.0 * same_dyn / kSteps, 100.0 * same_prog / kSteps);
    return 0;
}
'''


def main():
    rp = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    dr = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    helpers = between(rp, "[[gnu::noinline, gnu::cold]] void payload_short(", "int64_t st_barriers, st_ub_updates")
    cases = between(rp, "        case NOP_SET_RT: s.rt = payload<nvn_p_set_rt>(a, avail)", "        case NOP_RENDER_ENABLE:")
    # every field of the state dyn_pack reads is one the check above compares
    pack = block(dr, "int dyn_pack(const NvnState& s, const Targets& at,")
    dyn = block(CPP, "static void dyn_of(const NvnState& s, unsigned char* o) {")
    for f in sorted(set(re.findall(r"\bs\.(\w+)", pack))):
        if not re.search(r"\bs\.%s\b" % f, dyn):
            raise SystemExit("FAIL: dyn_pack reads s.%s, which no generation is checked for" % f)
    kept = block(dr, "inline bool dynamic_state_kept(")
    for need in ("cb.dyn_valid", "f.dyn_gen != state_dyn_gen(s)", "at.rt_serial != f.rt_serial", "at.rt_serial == ~0ull", "f.topo != topo",
                 "f.mesh != mesh", "f.wm_sig != wm_sig", "f.tex_gen != texture_destroy_generation()", "dump_on()"):
        if need not in kept:
            raise SystemExit("FAIL: dynamic_state_kept does not ask: " + need)
    if rp.count("ug[k] = gen_base") != 1 or "k < kSideGens; k++) ug[k] = gen_base" not in rp:
        raise SystemExit("FAIL: a queue's state taken up does not move its generations")
    with tempfile.TemporaryDirectory() as d:
        c, exe = Path(d) / "t.cpp", Path(d) / "t"

        def build(text, *flags):
            c.write_text(CPP.replace("HELPERS", helpers).replace("CASES", text), encoding="utf-8")
            b = subprocess.run(["g++", "-std=c++20", "-O2", "-w", *flags, "-I", str(ROOT / "gpu/vk"), "-I", str(ROOT / "gpu/render"), "-I", str(ROOT / "host"),
                                "-I", str(ROOT), str(c), "-o", str(exe)], capture_output=True, text=True)
            if b.returncode:
                raise SystemExit("FAIL: does not build\n" + b.stderr[:3000])
            return subprocess.run([str(exe)], capture_output=True, text=True)

        r = build(cases, "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", "-fno-sanitize=alignment")
        print(r.stdout.strip(), r.stderr[:1500])
        if r.returncode:
            raise SystemExit("FAIL: the state's commands")
        marks = [(m.start(), m.end(), m.group(0)) for m in re.finditer(r"\b(?:dyn_moved|prog_moved)\(s\)|\bset_dyn\(s, |\bset_vattr\(s, to, std::min\(v\.n, 16\)\)", cases)]
        if len(marks) != 17:
            raise SystemExit("FAIL: %d places move a generation, not 17" % len(marks))
        for i, (at, end, what) in enumerate(marks):   # (each left out, the state set all the same: caught)
            put = {"dyn_moved(s)": "(void)0", "prog_moved(s)": "(void)0", "set_dyn(s, ": "memcpy("}.get(what, "memcpy(s.vattr, to, sizeof to), s.nvattr = std::min(v.n, 16)")
            if build(cases[:at] + put + cases[end:]).returncode != 1:
                raise SystemExit("FAIL: the check passes with move %d of %d left out: %s" % (i, len(marks), cases[at - 90:end + 40]))
    print("PASS: the generations move with all they stand for (%d places)" % len(marks))


if __name__ == "__main__":
    main()
