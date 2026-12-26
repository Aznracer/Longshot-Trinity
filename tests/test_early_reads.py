"""gpu/vk/early_reads.h: what a recording begun before the game's signal would have read wrong is counted as a plain reckoning counts it, and the places that read
the game's memory for the recording say so. No GPU, no game."""
import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"
BROKEN = {
    "a read's last bytes left out": ("for (uint64_t i = 0; i < n; i += 8)", "for (uint64_t i = 0; i + 8 <= n; i += 8)"),
    "places not told apart": ("const uint64_t key = place * 31 + n + 1;", "const uint64_t key = place / 64 + n + 1;"),
    "a frame's changed one kept for the next": ("frames_changed += changed_now != 0, changed_now = 0;", "frames_changed += changed_now != 0;"),
    "a copy taken for a word": ("if (k == kCopy) return;", ""),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    text = (VK / "early_reads.h").read_text(encoding="utf-8")

    def run(d, name, src):
        d = Path(d) / name
        d.mkdir()
        (d / "early_reads.h").write_text(src, encoding="utf-8")
        exe = d / "t.exe"
        subprocess.run([a.cxx, "-std=c++20", "-O2", "-I", str(d), str(ROOT / "tests" / "early_reads_test.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True)

    with tempfile.TemporaryDirectory() as d:
        r = run(d, "good", text)
        print(r.stdout, end="")
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), "the count differs"
        for i, (name, (old, new)) in enumerate(BROKEN.items()):
            assert text.count(old) == 1, old
            assert run(d, "broken%d" % i, text.replace(old, new)).returncode != 0, "not caught: " + name
    replay, draw, memory = ((VK / n).read_text(encoding="utf-8") for n in ("vk_replay.cpp", "vk_draw.cpp", "vk_memory.cpp"))
    assert replay.count("early_look_word(addr, dst, n);") == 1 and replay.count("early_look_copy(addr, n);") == 1, "vk_replay.cpp: ub_read and ub_overlay"
    assert draw.count("early_look_copy(u.addr, n);") == 1 and memory.count("early_look_copy(gpu, size);") == 1, "a uniform's copy, the console order's"
    job = replay[replay.index("case JOB_EVENT_SIGNAL:   // (the CPU set an event"):]
    assert job.index("memory_generation();") < job.index("memory_take_capture(") < job.index("memory_early_begin(") < job.index("schedule();"), "the span begins with the signal's capture"
    print("PASS: the reads of an early start, and %d broken variants are caught" % len(BROKEN))


if __name__ == "__main__":
    main()
