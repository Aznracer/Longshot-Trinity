"""The GPU's own small ranges copied for a frame's tail (RX_VK_CONSOLE_ORDER; gpu/vk/vk_memory.cpp, CoCarry), over a made-up GPU with the game writing its next frame
over everything the moment it is let on: tests/tail_carry_test.cpp. And versions broken on purpose, which must be found out."""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
BROKEN = {
    "a copy used after the GPU wrote there": ("if (c.live && guest < c.guest + c.size && c.guest < guest + size) c.live = false;", ";"),
    "a copy of the frame before": ("    for (CoCarry& c : co_carry.c) c.live = false;\n", "", "        c.live = false;\n        if (c.size", "        if (c.size"),
    "a part of a range from its start": ("c->at + (guest - c->guest);", "c->at;"),
    "a bind that is too late not noted": ("    c->failed = std::max(1u, co_t.frame), co_carry.late++;\n", "    c->failed = std::max(1u, co_t.frame), co_carry.late++, *quiet = true;\n"),
    "the copies on top of each other": (" + (uint64_t)(&c - co_carry.c)) * kCarryMost;", ") * kCarryMost;"),
    "a range only partly in a copy": ("guest >= c.guest && guest + size <= c.guest + c.size) return &c;", "guest >= c.guest && guest < c.guest + c.size) return &c;"),
}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="g++")
    a = ap.parse_args()
    memory = (ROOT / "gpu/vk/vk_memory.cpp").read_text(encoding="utf-8")
    replay = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    first, middle, last = "struct CoCarry {\n", "} // namespace\n/// (vk_replay.cpp co_tail_split:", "void co_part_begins(uint64_t part) {"
    assert memory.count(first) == memory.count(middle) == memory.count(last) == 1, "the copies' text is not where this check cuts it"
    text = memory[memory.index(first):memory.index(last)].replace("} // namespace\n", "", 1)
    wrote = memory[memory.index("void co_gpu_wrote(uint64_t guest, uint64_t size) {"):]
    text += wrote[:wrote.index("\n}\n") + 3]
    # (where it is called: made in the part that ends there, which the game waits for; dropped where no tail came; and at each frame's end)
    split = replay[replay.index("void co_tail_split(VkCommandBuffer& cmd) {"):]
    split = split[:split.index("\n}\n")]
    places = [split.index(p) for p in ("memory_co_carry(cmd);", "g_co_tail = co_send_part = true;", "split_part(cmd);", "if (!began) memory_co_carry_drop();", "memory_co_tail_begin(began);")]
    assert places == sorted(places), "the copies are not made right before the tail"
    end = memory[memory.index("void memory_co_frame_end() {"):]
    assert end.index("memory_co_carry_drop();") < end.index("++co_t.frame"), "a copy outlives its frame"
    slow = memory[memory.index("BufferRef memory_co_bind_slow("):]
    slow = slow[:slow.index("\n}\n")]
    assert "if (const BufferRef r = carry_bind(gpu, guest, size, align, &quiet)) return r;\n        if (!quiet) memory_co_in_place(kCoGpuOwn, guest);" in slow, "a bind that is no copy may go unnoted"

    def run(d, t):
        w = Path(d)
        (w / "carry.inc").write_text(t, encoding="utf-8")
        exe = w / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O2", "-w", "-I", d, str(ROOT / "tests/tail_carry_test.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)

    with tempfile.TemporaryDirectory() as d:
        r = run(d, text)
        print(r.stdout, end="")
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), "a read found the wrong bytes"
        missed = []
        for what, change in BROKEN.items():
            t = text
            for old, new in zip(change[::2], change[1::2]):
                assert t.count(old) == 1, "%s: its line is gone" % what
                t = t.replace(old, new)
            if run(d, t).returncode == 0:
                missed.append(what)
        assert not missed, "broken on purpose and not found: " + ", ".join(missed)
    print("PASS: the tail's copies, and %d broken variants found" % len(BROKEN))


if __name__ == "__main__":
    main()
