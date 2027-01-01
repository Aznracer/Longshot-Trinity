"""gpu/vk/draw_runs.h: a draw the short way, like the one before it or back to one kept, binds what a draw made from nothing binds and does to its pass what that one may, over random
streams of draws, programs, textures, uniform updates, evictions, clears, passes and recordings; the comparison it makes of itself finds no difference; and variants with one of its questions left out are caught. No GPU, no game. Also where draw() calls it."""
import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import block  # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
ONE_LIST = ("{ return (uint32_t)(serial * 0x9E3779B97F4A7C15ull >> 56); }", "{ return 0; }")
FEW_WAYS = ("static constexpr uint32_t kWays = 1024, kHeads = 256;", "static constexpr uint32_t kWays = 64, kHeads = 256;")   # (the book is full again and again)
FEW_TABLES = ("static constexpr size_t kMost = 32;", "static constexpr size_t kMost = 2;")   # (each gives place to another soon)
BROKEN = {
    "uniform updates": (" && updates == o.updates", ""),
    "captures": (" && view == o.view", ""),
    "the submission": ("return stamp == o.stamp && updates", "return updates"),
    "the GPU's writes": (" && writes == o.writes", ""),
    "a stream's address": ("if (stands && v.address == bk.vbuf[b].address && v.size == bk.vbuf[b].size && (uint32_t)s.vstream[b].stride == bk.strides[b]) continue;", "if (stands) continue;"),
    "the strides of another state": ("if (stands && strides && ", "if (stands && "),
    "another program": ("((gen && gen == bk.cur_gen) || (s.prog.serial == bk.cur_serial && !std::memcmp(&s.prog, &r->prog, sizeof r->prog)))", "true"),
    "another pass": [("cmd == bk.cmd && st_passes == bk.pass && s.rt_serial", "s.rt_serial"), ("if (buffers < 0 || (!opens && (!ps.open || st_passes != bk.pass))) return", "if (buffers < 0) return")],
    "a pipeline bound by others": ("cb.pipeline != r.pipeline || ", ""),
    "streams bound by others": ("    if (!cb.vb_valid) std::memset(&cb.vb, 0xff, sizeof cb.vb);", ""),
    "dynamic state set by others": ("const bool bare = !cb.dyn_valid || ", "const bool bare = "),
    "descriptors pushed by others": ("pd.cmd == cmd && pd.layout == p.layout && pd.packed_n == r.n * 24 :", "true :"),
    "a set bound by others": (": pd.set_cmd == cmd && pd.set_layout == p.layout;", ": true;"),
    "another state": ("if (!alike || bk.state_of[r->no] != is) {", "if (!alike) {"),
    "a state's number: the viewport's half": (", h.add(now + DrawRun::kAt2, DrawRun::kTo2 - DrawRun::kAt2);", ";"),
    "a state's number: the blending's half": (", h.add(now + DrawRun::kAt1, DrawRun::kTo1 - DrawRun::kAt1)", ""),
    "a way made right for its pass keeps its old state's number": ("    bk.state_of[r.no] = run_state_hash(s);\n", ""),
    "a way in another state keeps its old state's number": ("            bk.state_of[r->no] = is;\n", ""),
    "textures registered anew": ("(registrations_generation() != r->registered || texture_destroy_generation() != r->destroyed ||\n", "(texture_destroy_generation() != r->destroyed ||\n"),
    "textures of an earlier submission": (" || texture_epoch() != r->epoch))) {", "))) {"),
    "a texture of another type": ("(!h || !was || run_answer(known, h) != run_answer(known, was)) && ", "(!h || !was) && "),
    "nothing where a texture was": ("(!h || !was || run_answer(known, h) != run_answer(known, was)) && ", "(run_answer(known, h ? h : was) != run_answer(known, was ? was : h)) && "),
    "a character's textures": ("    const bool defer = !character_draw(s, d);   // (v1.3.1:", "    const bool defer = true;   // (v1.3.1:"),
    "a texture the pass draws into": ("if (!run_readable(hr, targets) || targets) return", "if (!run_readable(hr, targets)) return"),
    "from a texture the pass draws into": ("if (good && !run_target_bits(k.tex)) r->movable", "if (good) r->movable"),
    "a depth texture not ready to be read": ("        if (!opens && t->layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL) return false;\n", ""),
    "a depth twin not read yet": ("if (depth_twin_pending(t) || temporal_scene_waits(t)) return false;", "if (temporal_scene_waits(t)) return false;"),
    "the scene before its first reader": ("if (depth_twin_pending(t) || temporal_scene_waits(t)) return false;", "if (depth_twin_pending(t)) return false;"),
    "an earlier pass's program": ("    if (is = ahead_program(s, ProgramKind::Graphics, types, cached_targets); is != &p) return no(kRunProgram);\n", ""),
    "the targets set again": ("r.pass == bk.pass && r.rt_serial == bk.rt_serial", "r.pass == bk.pass"),
    "a pass's first: the state's own targets": [("(targets(const_cast<NvnState&>(s)), cached_targets)", "cached_targets"), (" || at.rt_serial != s.rt_serial) return", ") return")],
    "the masks of the colours there are": ("!((m.mask ^ n.mask) & (uint32_t)((1ull << 4 * colours) - 1)) && ", ""),
    "a pass's first: how the depth was held before it": ("opening ? run_open_read_only(cmd, ps, cached_targets, samples, writes) :", "opening ? false :"),
    "a pass's first: how the depth was held before some steps it cannot go on from": (" && !run_resume_hazard(samples, writes));", ");"),
    "a pass's first: a depth texture drawn just before": ("        texture_transition_layout(cmd, o.read[i], VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);\n", ""),
    "a pass's first: the pass before ends for that": ("        if (o.read[i]->layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL) end_pass(cmd);\n", ""),
    "a pass's first: the draws before some steps": ("run_resume_hazard(r.samples, r.writes)) pass_resume_drop();", "run_resume_hazard(r.samples, r.writes)) (void)0;"),
    "a pass's first: one that goes on after a clear": ("(!opens || run_goes_on(ps, cached_targets, opening.layout)) && run_hazard(*r, ps)", "!opens && run_hazard(*r, ps)"),
    "a pass's first: targets with blocks": (" || at.has_block_images", ""),
    "a pass's first: a way for a pass that never began": ("    if (!opening) r.pass = bk.pass, ", "    r.pass = bk.pass, "),
    "the timing: whose draw it is": ("    if (gprof_on()) [[unlikely]] gprof_run(cmd, p.key);", "    (void)0;"),
    "the self-check: one place by way of two buffers": ("return at && at + ao == run_address(b) + bo;", "return false;"),
    "the self-check: what was written between its looks": ("if (asked && !as_short && (!as_whole || fresh >> i & 1 || !still)) {", "if (false) {"),
    "the self-check: a mistake is one": ("(!as_whole || fresh >> i & 1 || !still)", "true"),
    "the self-check: what was asked for anew": ("    r.fresh = fresh;\n", ""),
    "the self-check: a program that keeps differing": (" own.never = kRunDiffered;", " (void)0;"),
    "the self-check: one that differs once in a long time": ("own.differ >= 3 && own.differ * 500 > own.checks", "own.differ >= 3"),
    "the self-check: three far apart": ("run_st.all_checked[kind] - when[0] < 1000;", "run_st.all_checked[kind] - when[0] < 100000;"),
    "a way of the open pass given back": ("const int64_t old = std::min(of[used / 4], pass - 1);", "const int64_t old = of[used / 4];"),
    "when a way was drawn last": ("placed = r, pass_of[r->no] = pass, ", "placed = r, "),
    "what sort its targets were": ("sort_of[r->no] = sort, ", ""),
    "a full book forgets it all": ("if (!spares && used == kWays) give_back();", "if (!spares && used == kWays) forget();"),
    "a place given before the way is whole": ("if (spares) return ways[spare[spares - 1]].get();", "if (spares) return ways[spare[--spares]].get();"),
    "another translation's own way": ("        if (of && r->p != of) continue;\n", ""),
    "an earlier pass's pipeline": ("PipeEntry* const entry = ahead_pipeline(p, s, cached_targets, r.topo, types);", "PipeEntry* const entry = r.entry;"),
    "an earlier pass's textures": ("std::memcpy(r.packed + i * 24, &hr.img, 20);\n            if (targets)", "if (targets)"),
    "which targets it reads now": ("            if (targets) samples |= targets;\n            else r.movable |= 1ull << i;\n", "            r.movable |= 1ull << i;\n"),
    "what it writes now": ("    if (depth_writes_enabled(s, cached_targets)) writes |= 1u << 8;\n", ""),
    "a target it reads and writes": ("    if (samples & writes) return no(kRunFeedback);\n    if (cached_targets.depth", "    if (cached_targets.depth"),
    "how the depth is held": ("        else if (held != ps.depth_layout) return no(kRunLayout);\n", ""),
    "an earlier recording's words": ("std::memcpy(r.packed + i * 24, &words, 24);", ";"),
    "an earlier recording's copies": ("        r.placed = r.noted = 0;\n        run_gens_set(r, RunGens{~0ull, 0, 0, 0});\n", ""),
    "what is bound in the tail": ("    if (g_co_tail) run_gens_set(*r, RunGens{~0ull, 0, 0, 0});   // (all of it is asked for anew)\n", ""),
    "what the tail leaves bound": ("    if (g_co_tail) run_gens_set(*r, RunGens{~0ull, 0, 0, 0});   // (nor does what is bound there stand for the next)\n", ""),
    "the streams bound in the tail": ("uint64_t vb_stamp = g_co_tail ? ~0ull : bk.vb_stamp;", "uint64_t vb_stamp = bk.vb_stamp;"),
    "what the pass is told of it": ("        ps.sampled_targets |= r->samples, ps.sampled_alone |= (uint16_t)(r->samples & ~r->writes), ps.written |= r->writes;", "        ;"),
    "a hazard with the pass": ("return (r.samples & ps.written & ~r.writes) || (r.writes & ps.sampled_targets); }", "return r.writes & ps.sampled_targets; }"),
    "a handle read from memory": ("(sh.from_memory || std::memcmp(s.tex_gen", "(std::memcmp(s.tex_gen"),
    "what a handle is read through": ("return same(b.through[0], at.addr, at.size) && same(b.through[1], at.from, at.from_size);", "return true;"),
    "a handle written since": ("if (!stands || !bound || ", "if (!bound || "),
    "the bank a handle's buffer is in": (" || r.banks[i] != s.ssbo_gen[b.ns]", ""),
    "a storage buffer's bank": (" && from == at.from && from_size == at.from_size", ""),
    "how far a uniform buffer is read": ("uniform_quick(s, *b.st, b.index, &now, b.offset)", "uniform_quick(s, *b.st, b.index, &now, 0)"),
    "a table read again when something was written": (" && known->gens == gens", ""),
    "what a table is read by": (" && !std::memcmp(known->at, at, sizeof at)) return", ") return"),
    "a table in another pass": ("t.pass == pass_now && t.epoch", "t.pass >= 0 && t.epoch"),
    "a table in another submission": ("t.epoch == texture_epoch() && t.registered", "t.registered"),
    "a table's textures made anew": ("t.registered == registrations_generation() && ", ""),
    "a table brought up to date for another way": ("if (t == r.table[j] && t->version == r.table_version[j]) continue;", "if (t == r.table[j]) continue;"),
    "a table that asks for another translation": ("        if (t->first != r.table_first[j] && !run_holds(s, r, registrations_generation())) return why = kRunAnswer, -1;\n", ""),
    "a table's first, whatever its count": ("const uint32_t first = h[0] ? h[0] : stage_handle(s, *t.st, t.tex->handle_program, 0);", "const uint32_t first = h[0];"),
    "where descriptors lie past a table": ("            if (i >= table[j].before) at += table[j].tex->count;\n", ""),
    "a shadow map being drawn": ("                    if (tex->layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL) return false;\n", ""),
    "a shadow map's twin not read yet": ("if (run_target_bits(tex) || depth_twin_pending(tex)) return false;", "if (run_target_bits(tex)) return false;"),
    "a colour texture among the shadow maps": ("            if (view && tex && t.depth && !is_depth_format(tex->format)) view = VK_NULL_HANDLE, tex = nullptr;\n", ""),
    "a table that gave place to another": [FEW_TABLES, ("                if (a.is == is) a.is = nullptr;\n", "                ;\n")],
    "an array's other textures": ("tex_desc_memo::c2_handle_of(s, b.ns, *b.tex, b.element)", "tex_desc_memo::c2_handle_of(s, b.ns, *b.tex, 0)"),
    "an array's word": ("const uint32_t off = t.cbuf_offset + (element << t.size_shift);", "const uint32_t off = t.cbuf_offset;"),
    "what ends a pass": ("    if (jump && (!opens || run_goes_on(ps, cached_targets, opening.layout)) && run_hazard(*r, ps)) return run_no(bk, kRunHazard);\n", ""),
    "all the descriptors of a jump": ("if ((jump || images | buffers) && ", "if ((images | buffers) && "),
    "the constants of a jump": ("        push_constants(cmd, p, &cached_targets);\n", ""),
    "the state of a jump": ("    if (jump || restate) {\n", "    if (restate) {\n"),
    "a way half written": ("    r->pass = -1;   // (until it is whole)\n", ""),
    "copies in two streams taken unseen": ("return x && y && !std::memcmp(x, y, az);", "return x && y;"),
    "past a stream's end": ("return at + n <= s.size ? static_cast<const uint8_t*>(s.mapped) + at : nullptr;", "return static_cast<const uint8_t*>(s.mapped) + at;"),
    "a stream not come to yet": ("i < cur->si && i < cur->streams.size()", "i < cur->streams.size()"),
    # (every program in one list: the numbers of the test's few would hardly ever share one)
    "another program's way (v1.4.4's list)": [ONE_LIST, ("if (bk.state_of[i] != is || bk.serial_of[i] != s.prog.serial || bk.prim_of[i] != prim) continue;", "if (bk.state_of[i] != is) continue;"), ("h.add(&s.prog, sizeof s.prog), ", "")],
    "whose way was drawn last": ("cur = r, cur_serial = r->prog.serial, cur_gen = r->prog_gen, cur_prim = r->prim;", "cur = r; if (!cur_serial) cur_serial = r->prog.serial, cur_gen = r->prog_gen; cur_prim = r->prim;"),
    "the snow's set after another program (Longshot Trinity)": ("cb.pipeline = pl, cb.snow_layout = VK_NULL_HANDLE;", "cb.pipeline = pl;"),
    "a hidden model's draw (#9)": ("            hidden_depth_draw(p, s, d, cached_targets, skinned->depth != nullptr))\n", "            false)\n"),
    "a moving model's motion (#9)": ("    if (skinned && skinned->depth) [[unlikely]] temporal_note_skinned_draw(*skinned);\n", ""),
    "an upscaler sends every draw the whole way (#9)": ("if (opts.dlss_pre_bloom && temporal_hdr_input()) return", "if (temporal_hdr_input()) return"),
    "the snow's pipeline of a jump": ("            pl = snowed->pipeline;\n", ""),
    "the snow of another camera": (" && slot() != cb.snow_slot) return run_no(bk, kRunCall);", " && false) return run_no(bk, kRunCall);"),
    "a set not to be had": ("    if (!set) return false;\n    const RunShape& sh = *r.shape;\n    cur->pool_sets++", "    if (!set) return true;\n    const RunShape& sh = *r.shape;\n    cur->pool_sets++"),
}


# where a texture's handle lies in the state (run_word), against the read it stands for (tex_desc_memo.h): every offset of the bank, every stage
WORDS = r"""
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
constexpr int kNvnStages = 8;
struct NvnState { int before[7]; uint64_t tex[kNvnStages][128], samp[kNvnStages][128], img[kNvnStages][32]; };
namespace Shader { struct TextureDescriptor { uint32_t handle_program = ~0u, cbuf_index = 2, cbuf_offset = 0, size_shift = 3; bool has_secondary = false; uint32_t secondary_cbuf_index = 2,
    secondary_cbuf_offset = 0, shift_left = 0, secondary_shift_left = 0; bool shift_single_word = false; }; }
struct RunBuf { static constexpr uint32_t kNoWord = ~0u; };
%s
int main() {
    auto s = std::make_unique<NvnState>();
    uint64_t n = 1;
    for (auto* p : {&s->tex[0][0], &s->samp[0][0]}) for (int i = 0; i < kNvnStages * 128; i++) p[i] = n++ << 32 | n * 2654435761u % 0xffffffffu;
    for (int i = 0; i < kNvnStages * 32; i++) s->img[0][i] = n++ << 32 | n * 2654435761u % 0xffffffffu;
    int direct = 0;
    for (int ns = 0; ns < 5; ns++)
        for (uint32_t off = 0; off < 0xB00; off++)
            for (int k = 0; k < 3; k++) {
                Shader::TextureDescriptor t;
                t.cbuf_offset = off, t.has_secondary = k == 1, t.secondary_cbuf_offset = 0x20, t.secondary_shift_left = 20, t.shift_single_word = k == 2, t.shift_left = k == 2 ? 4 : 0;
                const uint32_t at = run_word(ns, t, 0);
                if (at == RunBuf::kNoWord) continue;
                uint32_t h;
                std::memcpy(&h, reinterpret_cast<const uint8_t*>(s.get()) + at, 4), direct++;
                if (at + 4 > sizeof *s || h != c2_handle_of(*s, ns, t, 0)) return printf("stage %%d, offset %%#x: %%#x\n", ns, off, h), 1;
            }
    return direct == 5 * (32 + 128 + 128) ? 0 : (printf("%%d words\n", direct), 1);
}
"""


def words(cxx, d):
    memo = (ROOT / "gpu/vk/tex_desc_memo.h").read_text(encoding="utf-8")
    runs = (ROOT / "gpu/vk/draw_runs.h").read_text(encoding="utf-8")
    cut = [block(memo, "[[gnu::always_inline]] inline uint32_t c2_read_word("), block(memo, "[[gnu::always_inline]] inline uint32_t c2_handle_of("), block(runs, "uint32_t run_word(")]
    (Path(d) / "words.cpp").write_text(WORDS.replace("%s", "\n".join(cut)).replace("%%", "%"), encoding="utf-8")
    exe = Path(d) / ("words.exe" if sys.platform == "win32" else "words")
    subprocess.run([cxx, "-std=c++20", "-O1", "-w", str(Path(d) / "words.cpp"), "-o", str(exe)], check=True)
    r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
    assert r.returncode == 0, "a texture's handle is not where it is looked for: " + r.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    ap.add_argument("--quick", action="store_true", help="without the broken variants")
    ap.add_argument("--only", action="append", default=[], help="of the broken variants, those with these words")
    a = ap.parse_args()
    text = (ROOT / "gpu/vk/draw_runs.h").read_text(encoding="utf-8")
    # (the namespaces and the log's half, which the stand-ins do without)
    body = re.sub(r"^namespace \{\n", "", text, count=1, flags=re.M)
    body = body[:body.index("\nvoid draw_runs_log(") + 1]
    end = body.rindex("}   // namespace\n")   # (draw_run_bound comes after it)
    body = body[:end] + body[end + len("}   // namespace\n"):]
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    assert draw.index('#include "prog_memo.h"') < draw.index('#include "draw_runs.h"') < draw.index("\nvoid draw(VkCommandBuffer cmd, NvnState& s, const DrawArgs& d) {")
    whole = draw[draw.index("\nvoid draw(VkCommandBuffer cmd, NvnState& s, const DrawArgs& d) {"):]
    whole = whole[:whole.index("\n}\n")]
    assert whole.index("RunCheck run_check;") < whole.index("draw_run_next(cmd, s, d, run, run_check)") < whole.index("Targets at ="), "the short way comes first, its check outlives the draw"
    assert whole.rstrip().endswith("draw_run_begin(cmd, s, d, p, pe, pl, topo, at, samples, writes);"), "a run begins with a whole draw's end"
    # (what draw() does by a program's key it does in each pass: such a one is not kept for the next)
    keys = {k.lower() for k in re.findall(r"\b(?:cp->|p\.)key == (0x[0-9a-fA-F]+)", whole)}
    listed = {k.lower() for k in re.findall(r"0x[0-9a-f]{8,}", block(body, "[[gnu::noinline, gnu::cold]] RunShape* run_shape_make("))}
    assert len(keys) >= 5 and keys <= listed, "draw() has something of its own for %s" % sorted(keys - listed)
    assert "if (!d.indirect && !depth_fb && !prev_depth_fb && !pre_recorded) draw_run_begin(" in whole

    def changed(name, change):
        t = body
        for old, new in change if isinstance(change, list) else [change] if change else []:
            assert t.count(old) == 1, "%s: %r is there %d times" % (name, old, t.count(old))
            t = t.replace(old, new)
        return t

    for name, change in BROKEN.items():   # (known before the long part)
        changed(name, change)

    def run(d, name, change=None):
        w = Path(d) / name
        w.mkdir()
        (w / "draw_runs.h").write_text(changed(name, change), encoding="utf-8")
        (w / "snow_bind.inc").write_text(block((ROOT / "gpu/vk/draw_snow.h").read_text(encoding="utf-8"), "void snow_bind("), encoding="utf-8")
        exe = w / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", "-I", str(w), str(ROOT / "tests/draw_runs_test.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True, timeout=600)

    with tempfile.TemporaryDirectory() as d:
        words(a.cxx, d)
        r = run(d, "good")
        print(r.stdout[-1500:], end="")
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), "the short way differs"
        for name, change in (("every program in one list", ONE_LIST), ("room for two tables", FEW_TABLES), ("room for few ways", FEW_WAYS)):
            r = run(d, name.replace(" ", "-"), change)
            assert r.returncode == 0 and r.stdout.endswith("OK\n"), "the short way differs with %s: %s" % (name, r.stdout[-300:])
        if not a.quick:
            with ThreadPoolExecutor(2) as pool:
                these = {name: change for name, change in BROKEN.items() if not a.only or any(o in name for o in a.only)}
                missed = [name for name, r in zip(these, pool.map(lambda x: run(d, "broken%d" % x[0], x[1]), enumerate(these.values()))) if r.returncode == 0]
            assert not missed, "not caught: " + ", ".join(missed)
    print("PASS: draws in a row" + ("" if a.quick else ", and %d broken variants caught" % len(these)))


if __name__ == "__main__":
    main()
