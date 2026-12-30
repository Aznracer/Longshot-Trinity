"""A frame's recording begun before the game's signal (gpu/vk/early_start.h, RX_VK_EARLY_START): the account of what it took from the game's memory and left there gives
the same as a recording made after the signal; the render thread's side of it, its own text, under a small model of streams, jobs and a late game; and the places that
read or write the game's memory for the recording say so. No GPU, no game."""
import argparse
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"
BROKEN = {
    "a changed page's copy left as it was": ("if (!e.left && !h.changed(e.gpu, e.n, e.gen)) break;\n                tmp_.resize((size_t)e.n);   //", "break;\n                tmp_.resize((size_t)e.n);   //"),
    "the stream's updates forgotten": ("if (e.kind == kOverlay) h.updates(e.gpu, tmp_.data(), e.n, e.first, e.lim);", ""),
    "a write seen by a read before it": ("            if (writes_[(size_t)i].at >= upto) return;\n", ""),
    "the writes over a read in another order": ("std::sort(hits_.begin(), hits_.end());", "std::sort(hits_.rbegin(), hits_.rend());"),
    "a long write no short read sees": ("hits_.assign(wide_.begin(), wide_.end());", "hits_.clear();"),
    "a read over two lines that looks at one": ("for (uint64_t line = a; line <= b; line++)\n            for", "for (uint64_t line = a; line <= a; line++)\n            for"),
    "lines kept from the frame before": ("for (const Node& k : nodes_) heads_[slot(k.line)] = -1;\n        nodes_.clear(), wide_.clear();", "wide_.clear();"),
    "a write not seen by the reads after it": ("if (gpu < w_hi_ && w_lo_ < gpu + n) over(gpu, bytes, n, at_.size());", ""),
    "writes dropped": ("case kWrite: h.write(e.gpu, bytes_.data() + e.bytes, e.n), r.writes++; break;", "case kWrite: r.writes++; break;"),
    "a changed word not told": ("(size_t)e.n)) r.changed++, h.wrong(", "(size_t)e.n)) h.wrong("),
    "a turned condition not told": ("if (same != e.same) r.turned++", "if (false) r.turned++"),
    "a copy of what the GPU still wrote left as it was": ("if (!e.left && !h.changed(e.gpu, e.n, e.gen)) break;\n                tmp_.resize((size_t)e.n);   //",
                                                         "if (!h.changed(e.gpu, e.n, e.gen)) break;\n                tmp_.resize((size_t)e.n);   //"),
    "a word the GPU still wrote not looked at again": ("if (!e.left && !h.changed(e.gpu, e.n, e.gen)) break;\n                r.looked++;\n                tmp_.resize((size_t)e.n);\n                if (!h.read(e.gpu, tmp_.data(), e.n, false)) break;\n                over(e.gpu, tmp_.data(), e.n, i);\n                if (e.left)",
                                                       "if (!h.changed(e.gpu, e.n, e.gen)) break;\n                r.looked++;\n                tmp_.resize((size_t)e.n);\n                if (!h.read(e.gpu, tmp_.data(), e.n, false)) break;\n                over(e.gpu, tmp_.data(), e.n, i);\n                if (e.left)"),
    "such a word compared without the stream's updates": ("if (e.left) h.updates(", "if (false) h.updates("),
    "pointers looked at only where the page says so": ("if (!e.left && !h.changed(e.gpu, e.n, e.gen)) break;\n                r.looked++;\n                tmp_.resize((size_t)e.n);\n                if (!h.read(e.gpu, tmp_.data(), e.n, false)) break;\n                over(e.gpu, tmp_.data(), e.n, i);\n                bool same",
                                                       "if (!h.changed(e.gpu, e.n, e.gen)) break;\n                r.looked++;\n                tmp_.resize((size_t)e.n);\n                if (!h.read(e.gpu, tmp_.data(), e.n, false)) break;\n                over(e.gpu, tmp_.data(), e.n, i);\n                bool same"),
    "pointers taken by their bytes": ("same &= was == is || h.region(was) == h.region(is);", "same &= was == is;"),
    "pointers into another pool let by": ("same &= was == is || h.region(was) == h.region(is);", "same &= true;"),
    "a frame begun with a submission missing": ("now_ == expect_ && frame_ >= rest_until_", "frame_ >= rest_until_"),
    "no rest at a tail": ("weight_ = 0, rest_until_ = now + rest,", "weight_ = 0, rest_until_ = now,"),
    "a tail's rest that no signal clears": ("else rest_ = kRestNs;", "else (void)0;"),
    "a tail's wait for nothing never forgotten": ("if (weight_ > 0) weight_--;", "if (weight_ > 0) (void)0;"),
    "no rest": ("rest_until_ = frame_ + kRest, wrong_", "rest_until_ = 0, wrong_"),
    "a signal taken over a job that stands in its way": ("if (s == Stands::kStops) return stop = at, -1;", "if (s == Stands::kStops) stop = at;"),
    "a signal behind registrations not seen": ("        at++;\n    }\n    return -1;", "        return -1;\n    }\n    return at;"),
}
LOOP_BROKEN = {
    "parts go out before the signal": ("    rec_parts = kMaxParts - 1;   // (no part ends", "    // (no part ends"),
    "the stream's reset undone by the signal": ("!ours || (met && v == early.want)", "!ours || met"),
    "a tail that waits for ever": ("if (!other && left > 0) {", "if (true) {"),
    "a signal counted done before the jobs in front of it": ("        if (!turn) continue;\n", ""),
    "a signal's place gone from the queue": ("                    q_jobs[(size_t)at] = std::move(place);", "                    q_jobs.erase(q_jobs.begin() + at);"),
    "a signal taken from behind a submit": ("    default: return S::kStops;", "    default: return S::kLets;"),
    "a present before the signal lost": ("early.after.push_back(std::move(j)); continue;", "continue;"),
    "more of the frame forgotten": ("            q.later.push_back({std::move(j.handles), j.value});\n            burst_value", "            burst_value"),
}


def between(text, a, b, keep_b=False):
    i = text.index(a)
    j = text.index(b, i)
    return text[i:j + (len(b) if keep_b else 0)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    head = (VK / "early_start.h").read_text(encoding="utf-8")
    replay, draw, memory = ((VK / n).read_text(encoding="utf-8") for n in ("vk_replay.cpp", "vk_draw.cpp", "vk_memory.cpp"))

    def build(d, name, header, cpp):
        d = Path(d) / name
        d.mkdir()
        (d / "early_start.h").write_text(header, encoding="utf-8")
        (d / "t.cpp").write_text(cpp, encoding="utf-8")
        exe = d / "t.exe"
        subprocess.run([a.cxx, "-std=c++20", "-O2", "-I", str(d), str(d / "t.cpp"), "-o", str(exe), "-pthread"], check=True)
        return exe

    def run(exe, *args):
        try:
            return subprocess.run([str(exe), *args], capture_output=True, text=True, timeout=120)
        except subprocess.TimeoutExpired:
            return subprocess.CompletedProcess([], 124, "stuck", "")

    account = (ROOT / "tests" / "early_start_test.cpp").read_text(encoding="utf-8")
    loop = (ROOT / "tests" / "early_start_loop.cpp").read_text(encoding="utf-8")
    job = between(replay, "enum JobKind {", "};", True) + "\n" + between(replay, "enum MoveKind {", "};", True) + "\n" + between(replay, "struct Job {", "\n};", True)
    queue = between(replay, "struct LaterSubmit {", "\n};", True) + "\n" + between(replay, "struct QueueRun {", "\n};", True)
    early = between(replay, "struct {\n    early_start::Guard guard;", "void early_start_log(double presents) {")

    def loop_of(text):
        return loop.replace("@JOB@", job).replace("@QUEUE@", queue).replace("@EARLY@", text)

    with tempfile.TemporaryDirectory() as d:
        r = run(build(d, "good", head, account))
        print(r.stdout, end="")
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), "the account differs from a recording made after the signal"
        for i, (name, (old, new)) in enumerate(BROKEN.items()):
            assert head.count(old) == 1, old
            assert run(build(d, "broken%d" % i, head.replace(old, new), account)).returncode != 0, "not caught: " + name
        exe = build(d, "loop", head, loop_of(early))
        for mode in ("0", "1"):
            for _ in range(6):
                r = run(exe, mode)
                if r.returncode != 3:   # (3: the machine too busy for the frames to begin early)
                    break
            print(r.stdout, end="")
            assert r.returncode == 0 and r.stdout.endswith("OK\n"), "the render thread's early start"
        for i, (name, (old, new)) in enumerate(LOOP_BROKEN.items()):
            assert early.count(old) == 1, old
            exe = build(d, "loop%d" % i, head, loop_of(early.replace(old, new)))
            assert any(run(exe, m).returncode not in (0, 3) for m in ("0", "1") * 4), "not caught: " + name

    # the places that say what they take and leave
    assert replay.count("if (!read_for_word(addr, dst, n)) return false;\n    early_read_over(addr, dst, n, lim);") == 1 and replay.count("if (!read_for_copy(addr, p, n)) std::memset(p, 0, n);\n    early_overlaid(") == 1 and replay.count("early_overlaid(addr, p, n, first, lim);") == 1, "vk_replay.cpp: ub_read and ub_overlay"
    assert replay.count("early_condition(r.addr, x, y);") == 1, "vk_replay.cpp: a condition's values"
    assert re.search(r"early_read\(indirect, g, 12\);", draw) and re.search(r"early_copied\(u\.addr, cur->mapped \+ at, n\);", draw), "vk_draw.cpp: a dispatch's size, a uniform's copy"
    # (each mark of a write in place goes through one of the two that keep it back)
    assert len(re.findall(r"\bearly_in_place_write\(", memory)) == 4 and len(re.findall(r"\bwb_pages_note\(", memory)) == 4, "vk_memory.cpp: a mark of a GPU write made in another place"
    slow = memory[memory.index("BufferRef memory_co_bind_slow("):]
    assert slow.index("stream_copy_aligned(") < slow.index("early_copied(gpu, stream_host(r), size);") < slow.index("\n}\n"), "vk_memory.cpp: the console order's copy"
    assert slow.index("read_for_copy(gpu, was.data(), size)") < slow.index("early_copied("), "vk_memory.cpp: the console order's copy, without a wait"
    # (a copy changed after it is made says so, or is made again over the change: Grass distance was the one, and is the game's own now, game/oot_grass.c)
    assert "grass_patch(" not in draw and "rec_grass_reach" not in draw, "vk_draw.cpp: a copy changed after it is made (early_start.h)"
    # reads that say nothing of what they are for: pointer_table's (vk_bank.cpp) and, small ones, taken for it before the signal. The rest of these are diagnostics,
    # the upscalers' (no early start with one): a new one here says what it is for, or joins them
    bank = (VK / "vk_bank.cpp").read_text(encoding="utf-8")
    assert bank.count("memory_read_as_submitted(") == 1 and "b.size > 0x100) continue;" in bank and "memory_read_as_submitted(b.addr, w, (uint64_t)words * 8)" in bank, "vk_bank.cpp: pointer_table's read"
    assert "if ((v & 3) || v < (1ull << 32) || v >= (1ull << 40) || !host->gpu_guest(v) || bound(v)) continue;" in bank and "return (v & 3) || v < (1ull << 32) || v >= (1ull << 40) || !host->gpu_guest(v) ? 0 : gpu_pool_start(v);" in memory, "a pointer is one by the same rule"
    assert len(re.findall(r"(?<!_)memory_read_as_submitted\(", draw)) == 7, "vk_draw.cpp: a read as submitted that says nothing of what it is for (early_start.h)"
    whole = memory[memory.index("bool memory_read_as_submitted(uint64_t gpu, void* dst, uint64_t n) {"):]
    whole = whole[:whole.index("\n}\n")]
    assert whole.index("early_scan_begin(n);") < whole.index("submitted_read_unlocked(") and whole.count("return early_scan_end(") == 2 == whole.count("return "), "vk_memory.cpp: each such read noted"
    late = memory[memory.index("void late_defer_cpu_read(uint32_t page, uint64_t gen, uint32_t slot, VmaAllocation alloc, uint8_t* map, uint64_t lo, uint64_t hi) {"):]
    assert late.index("early_leave_late(page)) return;") < late.index("late_defer.erase(it);"), "vk_memory.cpp: a page taken while the GPU writes it stays late for the signal"
    for fn, keeps in (("int guest_cpu_write(", "early_kept() && !early_now"), ("void note_direct_write(", "early_keep_mark(size <= (1u << 20) ? kEarlySmall : kEarlyInPlace"),
                      ("void memory_note_gpu_write(", "early_keep_mark(kEarlyGuessed")):
        body = memory[memory.index(fn):]
        assert keeps in body[:body.index("\n}\n")], "vk_memory.cpp: " + fn
    for fn in ("void occ_slot_visible(", "void occ_collect("):   # (an earlier frame's, or for the game at once)
        body = replay[replay.index(fn):]
        assert "EarlyWritesNow" in body[:body.index("\n}\n")], "vk_replay.cpp: " + fn
    print("PASS: the early start; %d broken accounts and %d broken loops are caught" % (len(BROKEN), len(LOOP_BROKEN)))


if __name__ == "__main__":
    main()
