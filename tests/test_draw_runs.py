"""gpu/vk/draw_runs.h: a draw the short way binds what a draw made from nothing binds, over random streams of draws, textures, uniform updates, evictions, clears, passes and
recordings; the comparison it makes of itself finds no difference; and variants with one of its questions left out are caught. No GPU, no game. Also where draw() calls it."""
import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
BROKEN = {
    "uniform updates": (" && updates == r.updates", ""),
    "captures": (" && view == r.view", ""),
    "the submission": ("const bool stands = stamp == r.stamp && updates", "const bool stands = updates"),
    "the GPU's writes": (" && writes == r.writes", ""),
    "a stream's address": ("if (stands && v.address == r.vbuf[b].address && v.size == r.vbuf[b].size) continue;", "if (stands) continue;"),
    "the strides of another state": ("    r.vb_stamp = ~0ull;   // (the strides may be others: every stream looked at)\n", ""),
    "another program": ("return run_no(kRunProgram);", "run_no(kRunProgram);"),
    "another pass": ("cmd != r.cmd || st_passes != r.pass) return run_no(kRunPass);", "cmd != r.cmd || st_passes != r.pass) run_no(kRunPass);"),
    "a pipeline bound by others": ("cb.pipeline != r.pipeline || ", ""),
    "streams bound by others": (" || !cb.vb_valid || pd.cmd", " || pd.cmd"),
    "dynamic state set by others": (" || !cb.dyn_valid || !cb.vb_valid", " || !cb.vb_valid"),
    "descriptors pushed by others": ("pd.cmd != cmd || pd.layout != p.layout || pd.packed_n != r.n * 24 ||\n", "\n"),
    "another state": ("!(restate = run_restate(s, r)))\n        return run_no(kRunState);", "!(restate = run_restate(s, r)))\n        run_no(kRunState);"),
    "textures registered anew": ("        return run_no(kRunSlots);", "        run_no(kRunSlots);"),
    "a texture of another type": (" || run_answer(known, h) != run_answer(known, b.handle)) return -1;\n        const VkImageViewType", ") return -1;\n        const VkImageViewType"),
    "a handle read from memory": ("(r.ask || std::memcmp(s.tex_gen", "(std::memcmp(s.tex_gen"),
    "a storage buffer's bank": (" && from == b.from && from_size == b.from_size", ""),
    "how far a uniform buffer is read": ("uniform_quick(s, *b.st, b.index, &now, b.offset)", "uniform_quick(s, *b.st, b.index, &now, 0)"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    ap.add_argument("--quick", action="store_true", help="without the broken variants")
    a = ap.parse_args()
    text = (ROOT / "gpu/vk/draw_runs.h").read_text(encoding="utf-8")
    # (the namespaces and the log's half, which the stand-ins do without)
    body = re.sub(r"^namespace \{\n", "", text, count=1, flags=re.M)
    body = body[:body.index("}   // namespace\nvoid draw_runs_log(")]
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    assert draw.index('#include "prog_memo.h"') < draw.index('#include "draw_runs.h"') < draw.index("\nvoid draw(VkCommandBuffer cmd, NvnState& s, const DrawArgs& d) {")
    whole = draw[draw.index("\nvoid draw(VkCommandBuffer cmd, NvnState& s, const DrawArgs& d) {"):]
    whole = whole[:whole.index("\n}\n")]
    assert whole.index("RunCheck run_check;") < whole.index("draw_run_next(cmd, s, d, run, run_check)") < whole.index("Targets at ="), "the short way comes first, its check outlives the draw"
    assert whole.rstrip().endswith("draw_run_begin(cmd, s, d, p, pe, pl, topo, at, samples, vertex_complete);"), "a run begins with a whole draw's end"
    assert "if (!d.indirect && !depth_fb && !prev_depth_fb && !pre_recorded) draw_run_begin(" in whole

    def run(d, name, change=None):
        w = Path(d) / name
        w.mkdir()
        t = body
        if change:
            assert t.count(change[0]) == 1, "%s: %r is there %d times" % (name, change[0], t.count(change[0]))
            t = t.replace(*change)
        (w / "draw_runs.h").write_text(t, encoding="utf-8")
        exe = w / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", "-I", str(w), str(ROOT / "tests/draw_runs_test.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True, timeout=600)

    with tempfile.TemporaryDirectory() as d:
        r = run(d, "good")
        print(r.stdout[-1500:], end="")
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), "the short way differs"
        if not a.quick:
            missed = [name for i, (name, change) in enumerate(BROKEN.items()) if run(d, "broken%d" % i, change).returncode == 0]
            assert not missed, "not caught: " + ", ".join(missed)
    print("PASS: draws in a row" + ("" if a.quick else ", and %d broken variants caught" % len(BROKEN)))


if __name__ == "__main__":
    main()
