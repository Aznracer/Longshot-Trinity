"""gpu/vk/draw_stretches.h: the runs of draws other cores could record, counted as a slow reckoning of the same ops counts them; and where the replay calls it. No GPU, no game."""
import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"
BROKEN = {
    "other targets do not end one": ("if (draws && to != targets) end(kTargets, now());", ""),
    "timed from the last draw": ("if (!draws) began = now(), targets = to, kind = k;", "began = now(); if (!draws) targets = to, kind = k;"),
    "a stretch of 64 among the shorter": ("draws < 64 ?", "draws <= 64 ?"),
    "never emptied": ("            ends[e] = end_draws[e] = 0;\n", ""),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    text = (VK / "draw_stretches.h").read_text(encoding="utf-8")

    def run(d, name, src):
        d = Path(d) / name
        d.mkdir()
        (d / "draw_stretches.h").write_text(src, encoding="utf-8")
        exe = d / "t.exe"
        subprocess.run([a.cxx, "-std=c++20", "-O2", "-I", str(d), str(ROOT / "tests" / "draw_stretches_test.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True)

    with tempfile.TemporaryDirectory() as d:
        r = run(d, "good", text)
        print(r.stdout, end="")
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), "the count differs"
        for i, (name, (old, new)) in enumerate(BROKEN.items()):
            assert text.count(old) == 1, old
            assert run(d, "broken%d" % i, text.replace(old, new)).returncode != 0, "not caught: " + name
    replay = (VK / "vk_replay.cpp").read_text(encoding="utf-8")
    assert replay.count("if (!state_op) stretch_op(s, h.op);") == 1, "vk_replay.cpp: each op but the state's is no longer said to the counter"
    i = replay.index("void replay_thread_main()")
    loop = replay.index("        stretch_job_end();", i)
    assert loop < replay.index("rt_idle(fps_stats::kRtIdle)", i), "vk_replay.cpp: the render thread's wait counts as a stretch's time"
    print("PASS: the draw stretches, and %d broken variants are caught" % len(BROKEN))


if __name__ == "__main__":
    main()
