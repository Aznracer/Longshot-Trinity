#!/usr/bin/env python3
"""The program table (Longshot Trinity v0.8.75, from PC Longshot 4.3's #4274; gpu/vk/prog_memo.h, RX_VK_PROG_MEMO): random draws and
dispatches, with textures bound and registered anew, uniform updates, buffers, programs, vertex inputs and target types set and the
tone mapper turned over between them. Every program the table gives has to be of the bound stages, inputs and types and to answer as
what is bound does by vk_shader.cpp's own still_valid, cut from the source. Mutants of the table's checks have to be caught."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import between, block  # noqa: E402

PRE = r'''
#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <random>
#include <vector>
#include "flat_map.h"
using u32 = uint32_t;
namespace Shader {
ENUMS
struct TextureDescriptor { TextureType type{}; bool is_depth{}, is_integer{}, has_secondary{}, shift_single_word{}; u32 cbuf_index{}, cbuf_offset{}, shift_left{},
    secondary_cbuf_index{}, secondary_cbuf_offset{}, secondary_shift_left{}, count{1}, size_shift{}, handle_program{~0U}; bool type_fixed{}; };
struct ImageDescriptor { ImageFormat format{}; bool is_integer{}; u32 cbuf_index{}, cbuf_offset{}, count{1}, size_shift{}, handle_program{~0U}; };
}
enum VkFormat { VK_FORMAT_UNDEFINED, VK_FORMAT_R8_UINT, VK_FORMAT_R8_SINT, VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8_SINT, VK_FORMAT_R8G8B8A8_UINT,
    VK_FORMAT_R8G8B8A8_SINT, VK_FORMAT_R16_UINT, VK_FORMAT_R16_SINT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16_SINT, VK_FORMAT_R16G16B16A16_UINT,
    VK_FORMAT_R16G16B16A16_SINT, VK_FORMAT_R32_UINT, VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32B32A32_UINT,
    VK_FORMAT_R32G32B32A32_SINT, VK_FORMAT_A2B10G10R10_UINT_PACK32, VK_FORMAT_S8_UINT, VK_FORMAT_FLOATS };
constexpr int kNvnStages = 8;
struct Sd { uint64_t data, control; };
struct Prog { uint32_t magic, nstage; Sd sd[6]; uint64_t serial; };
struct Buf { uint64_t addr, size; };
struct NvnState { Prog prog{}; bool has_prog = true; Buf ubo[kNvnStages][16]{}, ssbo[kNvnStages][16]{};
    uint64_t tex[kNvnStages][128]{}, samp[kNvnStages][128]{}, img[kNvnStages][32]{}; uint32_t vattr[16]{}; int nvattr = 0;
    uint64_t bind_gen = 1, tex_gen[kNvnStages]{}, ssbo_gen[kNvnStages]{}; };
struct nvn_desc { int format; };
struct nvn_tex { nvn_desc d; int target; };
struct nvn_view { bool set_format; int format; };
struct VkFormatInfo { VkFormat format; };
static VkFormatInfo vk_format(int f) { return {(VkFormat)f}; }
struct Info { std::vector<Shader::TextureDescriptor> texture_descriptors; std::vector<Shader::ImageDescriptor> image_descriptors; };
struct Stage { int nvn_stage = 0; Info info; };
struct Program { std::atomic<bool> ready{false}; bool failed = false; std::vector<Stage> stages; uint64_t key = 0, variant = 0;
    struct Answer { uint16_t stage, desc; uint8_t type; bool image = false; }; std::vector<Answer> answers;
    uint64_t t_serial = 0, t_types = 0; uint32_t t_vattr[16]{}; int t_nvattr = 0, t_kind = 0, t_tonemap = 0; };
enum class ProgramKind { Graphics, Compute, Mesh };
static bool quiet = true;
static int logged_differences = 0;
static void logf(const char* f, ...) { if (strstr(f, "the table has")) logged_differences++; if (quiet) return; va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
static bool env_value_off(const char* e) { return !strcmp(e, "0") || !strcmp(e, "off"); }
template <class T> T& tls_make(T*& slot) { slot = new T(); return *slot; }
#define TLS_OBJECT(name, ...) thread_local __VA_ARGS__* name##_tls = nullptr; inline __VA_ARGS__& name() { auto* p = name##_tls; return p ? *p : tls_make(name##_tls); }
// ---- the world the draws are in
struct Slot { bool ok = false; nvn_tex t{}; nvn_view v{}; bool has_view = false; uint32_t version = 0; };
static std::vector<Slot> slots(70000);
static uint64_t reg_gen = 1, ub_gen = 1, cap_view = 1, prog_gen = 1, ubo_gens[10];
static bool tonemap_now = false;
static std::map<uint64_t, uint32_t> memory_;
static NvnState S;
static uint64_t registrations_generation() { return reg_gen; }
static uint32_t texture_slot_version(int id) { return (size_t)id < slots.size() ? slots[id].version : 0; }
static bool texture_of(int id, nvn_tex* t, nvn_view* v, bool* hv) { if ((size_t)id >= slots.size() || !slots[id].ok) return false; *t = slots[id].t, *v = slots[id].v, *hv = slots[id].has_view; return true; }
static uint64_t ub_generation() { return ub_gen; }
static uint64_t memory_capture_view() { return cap_view; }
static const uint64_t* state_ubo_gen(const NvnState&) { return ubo_gens; }
static uint64_t state_prog_vattr_gen(const NvnState&) { return prog_gen; }
static bool scene_tonemap_on() { return tonemap_now; }
static Shader::TextureType handle_texture_type(uint32_t handle) { nvn_tex t; nvn_view v; bool hv; if (!texture_of((int)(handle & 0xFFFFF), &t, &v, &hv)) return Shader::TextureType::Color2D; return (Shader::TextureType)t.target; }
namespace tex_desc_memo {
C2
}
static uint32_t stage_cbuf_word(const NvnState& s, const Stage& st, uint32_t index, uint32_t offset) {
    if (index == 2) return tex_desc_memo::c2_read_word(s, st.nvn_stage, offset);
    if (index >= 3) { const auto it = memory_.find(s.ubo[st.nvn_stage][index - 3].addr + offset); return it != memory_.end() ? it->second : 0; }
    if (index == 0) return (uint32_t)s.ssbo[st.nvn_stage][offset / 16 % 16].addr;
    return 0;
}
static uint32_t stage_handle(const NvnState& s, const Stage& st, uint32_t program, uint32_t element = 0) {
    const auto it = memory_.find(s.ssbo[st.nvn_stage][program % 16].addr + 8 * element); return it != memory_.end() ? it->second : 0; }
HANDLE_IS_INTEGER
// ---- vk_shader.cpp's own rule
STILL_VALID
// ---- vk_draw.cpp's reading of a handle
HANDLE_OF
// ---- the pick as it is without the table (its caches left out)
static std::vector<std::unique_ptr<Program>> all;
struct Shape { std::vector<Stage> stages; };
static std::map<uint64_t, Shape> shapes;   // (by serial)
static int64_t picks;
static const Program* program_for(const NvnState& s, ProgramKind kind, const uint8_t ct[8]) {
    picks++;
    if (!s.has_prog) return nullptr;
    uint64_t types; memcpy(&types, ct, 8);
    const bool g = kind == ProgramKind::Graphics;
    for (auto& p : all)
        if (p->t_serial == s.prog.serial && p->t_kind == (int)kind && p->t_types == types && p->t_tonemap == tonemap_now &&
            (!g || (p->t_nvattr == s.nvattr && !memcmp(p->t_vattr, s.vattr, sizeof s.vattr)))) {
            if (!p->ready.load()) { p->ready = true; return p.get(); }   // (made the next time it is asked for)
            if (still_valid(s, *p)) return p.get();
        }
    auto p = std::make_unique<Program>();
    p->t_serial = s.prog.serial, p->t_kind = (int)kind, p->t_types = types, p->t_tonemap = tonemap_now, p->t_nvattr = s.nvattr;
    memcpy(p->t_vattr, s.vattr, sizeof s.vattr);
    p->stages = shapes[s.prog.serial].stages;
    p->key = s.prog.serial * 31 + types + tonemap_now, p->variant = all.size();
    for (uint16_t i = 0; i < p->stages.size(); i++) {
        for (uint16_t k = 0; k < p->stages[i].info.texture_descriptors.size(); k++) p->answers.push_back({i, k, 0, false});
        for (uint16_t k = 0; k < p->stages[i].info.image_descriptors.size(); k++) p->answers.push_back({i, k, 0, true});
    }
    for (auto& a : p->answers) a.type = answer_of(answer_handle(s, *p, a), a.image);
    p->ready = all.size() % 5 != 0;
    all.push_back(std::move(p));
    return all.back().get();
}
'''
MAIN = r'''
#include "prog_memo.h"
int main(int argc, char** argv) {
    const long steps = argc > 1 ? atol(argv[1]) : 400000;
    if (argc > 2) setenv("RX_VK_PROG_MEMO", argv[2], 1);
    std::mt19937 r(7);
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
    for (int p = 1; p <= 40; p++) {   // (the programs: 1 or 2 graphics stages, task and mesh ones, or a compute one)
        Shape& sh = shapes[(uint64_t)p];
        const int kind = p % 8 == 0 ? 1 : p % 8 == 1 ? 2 : 0, stages = kind == 1 ? 1 : 1 + n(2);
        for (int i = 0; i < stages; i++) {
            Stage st;
            st.nvn_stage = kind == 1 ? 5 : kind == 2 ? 6 + i : i;
            const int nt = p % 5 == 0 ? 0 : n(4);
            for (int k = 0; k < nt; k++) {
                Shader::TextureDescriptor d;
                d.type = (Shader::TextureType)n(9), d.is_depth = n(3) == 0, d.is_integer = n(3) == 0, d.type_fixed = n(2);
                const int where = n(10);
                d.cbuf_index = where < 7 ? 2 : where < 9 ? 3 + n(3) : 0, d.cbuf_offset = d.cbuf_index == 2 ? 0x20 + 8 * n(6) : 8 * n(6);
                if (where == 6 && n(3) == 0) d.cbuf_offset += 4;
                if (n(5) == 0) d.has_secondary = true, d.secondary_cbuf_index = d.cbuf_index, d.secondary_cbuf_offset = 0x568 + 8 * n(4), d.secondary_shift_left = 20;
                else if (n(8) == 0) d.shift_single_word = true, d.shift_left = 1;
                if (n(12) == 0) d.handle_program = n(4);
                st.info.texture_descriptors.push_back(d);
            }
            if (n(3) == 0) {
                Shader::ImageDescriptor d;
                d.format = (Shader::ImageFormat)n(8), d.is_integer = n(2), d.cbuf_index = n(4) ? 2 : 3, d.cbuf_offset = d.cbuf_index == 2 ? 0x120 + 8 * n(4) : 8 * n(4);
                st.info.image_descriptors.push_back(d);
            }
            sh.stages.push_back(st);
        }
    }
    const auto bind = [&](uint64_t& to, uint64_t v, int stage) { if (to != v) to = v, S.bind_gen++, S.tex_gen[stage] = S.bind_gen; };
    const auto set_prog = [&](int p) { if (S.prog.serial != (uint64_t)p) S.prog = {0x50, (uint32_t)shapes[p].stages.size(), {{(uint64_t)p * 256, 1}}, (uint64_t)p}, S.bind_gen++, prog_gen++; };
    set_prog(3);
    uint8_t ct[8]{};
    long wrong = 0;
    for (long step = 0; step < steps; step++) {
        for (int k = n(3); k > 0; k--) {
            const int st = n(8);
            switch (n(14)) {
            case 0: case 1: case 2: bind(S.tex[st][n(6)], n(9) ? id() : 0, st); break;
            case 3: bind(S.samp[st][n(4)], n(4), st); break;
            case 4: bind(S.img[st][n(4)], id(), st); break;
            case 5: S.ubo[st][n(3)] = {0x1000ull * (1 + n(40)), 64}, S.bind_gen++, ubo_gens[st] = S.bind_gen; break;
            case 6: S.ssbo[st][n(6)] = {0x1000ull * (1 + n(40)), 64}, S.bind_gen++, S.ssbo_gen[st] = S.bind_gen; break;
            case 7: if (n(3) == 0) memory_[0x1000 * (1 + n(40)) + 8 * n(8)] = id(), n(2) ? ub_gen++ : cap_view++; break;
            case 8: if (n(12) == 0) reg(id()); break;
            case 9: case 10: set_prog(1 + (n(4) ? n(12) : n(40))); break;
            case 11: { const uint32_t v = n(2); int i = n(3); if (S.vattr[i] != v) S.vattr[i] = v, prog_gen++; if (n(3) == 0 && S.nvattr != (i & 3)) S.nvattr = i & 3, prog_gen++; break; }
            case 12: ct[0] = (uint8_t)n(2); break;
            default: if (n(400) == 0) tonemap_now = !tonemap_now;
            }
        }
        const int p = (int)S.prog.serial;
        const ProgramKind kind = p % 8 == 0 ? ProgramKind::Compute : p % 8 == 1 ? ProgramKind::Mesh : ProgramKind::Graphics;
        const int64_t asked = picks;
        const Program* got = program_for_fast(S, kind, ct);
        if (picks != asked) continue;   // (program_for's own answer)
        uint64_t types; memcpy(&types, ct, 8);
        const bool g = kind == ProgramKind::Graphics;
        if (!got || !got->ready || got->t_serial != S.prog.serial || got->t_kind != (int)kind || got->t_types != types || got->t_tonemap != tonemap_now ||
            (g && (got->t_nvattr != S.nvattr || memcmp(got->t_vattr, S.vattr, sizeof S.vattr))) || !still_valid(S, *got)) {
            if (!wrong++) printf("step %ld: a program that is not the bound one's, or not for these textures\n", step);
        }
    }
    const ProgMemo& m = prog_memo();
    printf("%ld draws, %zu programs made: %.1f%% the last one's, %.1f%% from the table, %.1f%% by their types, %.1f%% picked; %ld wrong%s\n", steps,
           all.size(), 100.0 * m.by_last / steps, 100.0 * m.by_table / steps, 100.0 * m.by_types / steps, 100.0 * picks / steps, wrong, "");
    if (argc > 2) return m.checked == 0;
    return wrong ? 1 : (m.by_last < steps / 50 || m.by_table < steps / 200 || m.by_types < steps / 50 ? 2 : 0);
}
'''
MUTANTS = [
    ("a look at a program that got ready meanwhile", "answers->skip || !memo_answers_hold(s, *p, *answers, reg)", "answers->skip"),
    ("the textures' registrations", "if (e.reg != reg) return false;", ""),
    ("the bound textures", "return src[0] == e.src[0] && src[1] == e.src[1];", "return true;"),
    ("the slots' answers at a registration", "if (t.reg != reg) t.reg = reg,", "if (!t.reg) t.reg = reg,"),
    ("the tone mapper", "now != m.tonemap", "m.tonemap < 0"),
    ("the vertex inputs", "    const bool graphics = kind == ProgramKind::Graphics;", "    const bool graphics = false;"),
    ("the uniform updates", "b = mix(mix(1, ub_generation()), memory_capture_view());", "b = mix(1, memory_capture_view());"),
    ("the uniform buffers", "ug ? ug[i] : s.bind_gen", "0"),
    ("the program's generation", "m.last_gen == gen && ", ""),
    ("the answers compared", "if (got != c.expect) return false;", ""),
    ("the target types", "m.last->types == types && ", ""),
]


def main():
    sh = (ROOT / "gpu/vk/vk_shader.cpp").read_text(encoding="utf-8")
    dr = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    tm = (ROOT / "gpu/vk/tex_desc_memo.h").read_text(encoding="utf-8")
    si = (ROOT / "gpu/vk/eden/shader_recompiler/shader_info.h").read_text(encoding="utf-8")
    enums = "".join(between(si, "enum class %s" % e, "};") + "};\n" for e in ("TextureType : u32 {", "ImageFormat : u32 {"))
    c2 = block(tm, "[[gnu::always_inline]] inline uint32_t c2_read_word(") + "\n" + block(tm, "[[gnu::always_inline]] inline bool c2_can_read(")
    rule = "\n".join(block(sh, m) for m in (
        "uint32_t descriptor_handle(const NvnState& s, const Stage& st, const Shader::TextureDescriptor& d) {",
        "uint32_t descriptor_handle(const NvnState& s, const Stage& st, const Shader::ImageDescriptor& d) {", "uint8_t texture_answer(uint32_t handle) {",
        "uint32_t answer_handle(", "uint8_t answer_of(uint32_t handle, bool image) {", "uint8_t canonical_answer(",
        "bool still_valid(const NvnState& s, const Program& p) {"))
    pre = PRE.replace("ENUMS", enums).replace("\nC2\n", "\n" + c2 + "\n")
    pre = pre.replace("HANDLE_IS_INTEGER", block(sh, "bool handle_is_integer(uint32_t handle) {")).replace("STILL_VALID", rule)
    pre = pre.replace("HANDLE_OF", "template <class D>\n" + block(dr, "uint32_t handle_of(const NvnState& s, const Stage& st, const D& d, uint32_t k) {"))
    head = (ROOT / "gpu/vk/prog_memo.h").read_text(encoding="utf-8")
    for need in ("cp = ahead_program(s, d.mesh ? ProgramKind::Mesh : ProgramKind::Graphics, types, at);",   # (ahead_draw.h: which asks the table)
                 "const Program* cp = program_for_fast(s, ProgramKind::Compute, types);"):
        if need not in dr:
            raise SystemExit("FAIL: vk_draw.cpp does not ask the table: " + need)
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)

        def run(text, *args, name="t"):
            (d / name).mkdir(exist_ok=True)
            (d / name / "prog_memo.h").write_text(text, encoding="utf-8")
            c = d / name / "t.cpp"
            c.write_text(pre + MAIN, encoding="utf-8")
            exe = d / name / "t"
            b = subprocess.run(["g++", "-std=c++20", "-O2", "-w", "-I", str(d / name), "-I", str(ROOT / "gpu/vk"), str(c), "-o", str(exe)],
                               capture_output=True, text=True)
            if b.returncode:
                raise SystemExit("FAIL: does not build (%s)\n%s" % (name, b.stderr[:3000]))
            return subprocess.run([str(exe), *args], capture_output=True, text=True)

        r = run(head, "600000")
        print(r.stdout.strip())
        if r.returncode:
            raise SystemExit("FAIL: the program table (%d)" % r.returncode)
        r = run(head, "100000", "check")
        if r.returncode:
            raise SystemExit("FAIL: RX_VK_PROG_MEMO=check checks nothing")
        for i, (what, a, b) in enumerate(MUTANTS):
            if head.count(a) != 1:
                raise SystemExit("FAIL: the mutant of %s has no place" % what)
            if run(head.replace(a, b), "150000", name="m%d" % i).returncode != 1:
                raise SystemExit("FAIL: without %s the check still passes" % what)
    print("PASS: the table gives the program the pick would, and each of its %d checks is needed" % len(MUTANTS))


if __name__ == "__main__":
    main()
