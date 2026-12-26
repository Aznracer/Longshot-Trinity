"""The frame loop in the console's order (RX_VK_CONSOLE_ORDER; gpu/vk/console_order.h, gpu/vk/vk_replay.cpp, gpu/vk/vk_memory.cpp, host/nvn_native.c).

The game's main thread waits at a frame's end for the GPU to be done with the frame before, and only then signals the frame it has just handed
over. Here that wait ends once the frame before is recorded and the GPU is past the last part of it that reads the game's memory where it lies, and
the rest of it comes right after the signal. The rules and the waits themselves are compiled and run over a made-up GPU (tests/console_order_test.cpp).
And the source, for what a run here does not show:
- a frame is said to be recorded only after its submit is made or held, on every way out of submit_recording, and which part of it was the last to read
  in place is kept before that;
- the part before a frame's tail goes to the GPU without it: submits held together have one signal, at their end;
- before a frame's tail every part counts whole; in it, whatever binds the game's memory for reading and is no copy is noted: each bind's own way in,
  and the two that all others go through. So are the programs that follow pointers and the storage buffers they write;
- a range the GPU is still to write, or a bind whose real size is not known, is never a copy;
- before the tail a copy is made only of pages the game was seen to change with the frame before still on the GPU, which are looked at at the signal, before
  its capture is taken; one whose bytes the GPU has changed since they were captured is left where it lies;
- the host pays after the signal, not before it, with its virtual core given up.

python -I -B tests/test_console_order.py [--cxx g++]
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]


def need(cond, why):
    if not cond:
        raise SystemExit("FAIL: " + why)


def cut(text, first, last):
    need(text.count(first) == 1 and text.count(last) == 1, f"the waits' text is not where this check cuts it: {first!r}, {last!r}")
    return text[text.index(first):text.index(last)]


def order(text, *parts):
    at = -1
    for p in parts:
        i = text.find(p, at + 1)
        if i < 0:
            return False
        at = i
    return True


def check_source(replay, memory, draw, native, internal):
    sub = replay[replay.index("void submit_recording(Recording& r"):replay.index("void part_submit(const PartSubmit& s) {")]
    need(order(sub, "post_part_submit({&r, signal.value", "co_note_recorded(whole);"), "a part handed to the recorder is said to be recorded before it is")
    need(order(sub, "~CoNote() { co_note_recorded(v); }", "std::lock_guard lk(dev.present_mu);"), "a frame may be said to be recorded with its submit not made")
    need(order(replay, "memory_co_recorded(v);", "co_recorded.store(v, std::memory_order_release);", "co_rec_cv.notify_all();"),
         "a frame is said to be recorded before its last part in place is kept")
    need("memory_end_submission(r.cmd, r.part);\n        full_barrier(r.cmd);\n        memory_co_frame_end();" in replay, "a frame does not end at its present's recording")
    split = replay[replay.index("void co_tail_split(VkCommandBuffer& cmd) {"):]
    split = split[:split.index("\n}\n")]
    need(order(split, "g_co_tail = co_send_part = true;", "split_part(cmd);", "co_send_part = false;", "const bool began = rec_cur && rec_cur->part != part;", "memory_co_tail_begin(began);"),
         "a tail may begin with no part of its own")
    need("upload_begun, co_send_part});" in replay and replay.count("pend.cbs.size() >= cap || co_send_part)") == 2 and replay.count("pend.cbs.size() >= cap || s.send)") == 2 and
         "pend.cbs.size() >= cap)" not in replay, "the part before a tail may be held, and sent as one with it: one signal for both")
    ops = replay[replay.index("void replay(VkCommandBuffer& cmd, NvnState& s"):]
    need(order(ops, "memory_co_tail_due(s.prog.serial)) co_tail_split(cmd);", "        switch (h.op) {", "memory_co_work(s.prog.serial, memory_co_in_place_n() != co_noted);", "maybe_split(cmd);"),
         "the tail's part does not end right before its first work, or a work is not counted")
    parts = memory[memory.index("void memory_recording_part(uint64_t part) {"):]
    need("if (g_co_on && !g_co_tail) co_part_begins(part);" in parts[:parts.index("\n}\n")], "a part before the tail does not count whole")
    # (every way a bind for reading comes)
    bind = memory[memory.index("BufferRef gpu_buffer_bind(uint64_t gpu, uint64_t size, bool written) {"):]
    need(order(bind[:1200], "if (written) texture_gpu_wrote(gpu, size);", "else if (g_co_tail) [[unlikely]] memory_co_read_in_place("), "a read left in place in the tail goes unnoted")
    plain = memory[memory.index("BufferRef gpu_buffer(uint64_t gpu, uint64_t size) {"):]
    need("if (g_co_tail) [[unlikely]] memory_co_read_in_place(" in plain[:400], "a plain buffer read in the tail goes unnoted")
    fast = draw[draw.index("inline BufferRef fast_read_bind(uint64_t addr, uint64_t size) {"):]
    geometry = draw[draw.index("inline BufferRef geometry_bind(uint64_t addr, uint64_t size) {"):]
    need(order(geometry[:500], "memory_co_bind(addr, size, 16)", "if (g_co_tail) [[unlikely]] return gpu_buffer_bind(addr, size, false);", "geometry_bind_at(addr, size)"),
         "a vertex or index bind that is no copy goes unnoted in the tail, or never is one")
    need(order(fast[:700], "memory_co_bind(addr, size, co_bind_align())", "tl_read_span_table.lookup("), "a remembered bind comes before the tail's copy")
    at = draw[draw.index("inline BufferRef geometry_bind_at(uint64_t addr, uint64_t size) {"):]
    need(order(at[:700], "if (g_co_tail) [[unlikely]] memory_co_in_place(kCoRead, addr);", "ReadSpanTable::span_matches("), "a bind of no known size goes unnoted in the tail")
    need("s.vbuf[b].size ? geometry_bind(vb_addr, vb_size) : geometry_bind_at(vb_addr, vb_size)" in draw and "geometry_bind_at(d.ibuf, 4)" in draw,
         "a bind of no known size may be a copy")
    need("if (pointers && g_co_on) memory_co_in_place(kCoPointers, p.key);" in draw and "memory_co_in_place(kCoWritten, p.key);" in draw and
         "memory_co_in_place(kCoBare, p.key);" in draw and "memory_co_in_place(kCoTexels, p.key);" in draw,
         "work that reads the game's memory by pointers, or writes storage buffers there, goes unnoted")
    slow = memory[memory.index("BufferRef memory_co_bind_slow("):memory.index("// ---- the exposure's sums, handed to the CPU frame by frame ----")]
    need(order(slow, "if (!co_t.pages->hit(guest, size)) return {};", "c.writes == g_co_writes", "memory_gpu_written(guest, size)", "memory_read_as_submitted(gpu, was.data(), size)",
               "if (std::memcmp(live, was.data(), size)) {", "const bool own = co_t.gpu.any(guest, size);", "if (own) {", "return {};", "stream_copy_aligned(was.data()"),
         "a range the GPU writes may be bound as a copy, or one with older bytes than the GPU has written there")
    need(slow.count("return {};") == 9 and slow.count("memory_co_in_place(") == 5, "a bind in the tail that is no copy may go unnoted")
    need(order(replay, "co_reset_take();\n", "memory_co_window();", "memory_take_capture(j.queue, completed());"), "the pages a signal brings are not looked at before its capture is taken")
    need("if (g_co_on) co_gpu_wrote(guest, size);" in memory and "if (g_co_on) co_cpu_wrote(c->pages.data(), c->pages.size());" in memory and
         "if (b && d.is_written && (bare || wide_n)) memory_note_gpu_write(base, n);" in draw, "who writes where is not kept")
    wrote = memory[memory.index("void co_gpu_wrote(uint64_t guest, uint64_t size) {"):]
    need(order(wrote[:500], "co_t.gpu.note(guest, size);", "if (g_co_tail || co_t.pages->hit(guest, size)) g_co_writes++;"), "a copy made before the GPU writes there is used after it")
    need("if (!bare && !wide_n && memory_co_cpu_quiet(base, n)) (void)0;" in draw, "a storage buffer the CPU writes too may be left out of what the game waits for")
    look = internal[internal.index("inline BufferRef memory_co_bind(uint64_t gpu, uint64_t size, uint64_t align) {"):]
    need(order(look[:300], "if (!g_co_tail) [[likely]] {", "if (!g_co_watch) return {};"), "with no page learned a draw before the tail is looked at")
    need("uniform_snapshot_on() || console_order_wanted()" in memory, "the GPU's writes are not noted for the copies")
    pay = native[native.index("static void co_signalled(void) {"):native.index("NV(nvnMemoryPoolInvalidateMappedRange)")]
    draw_at = draw[draw.index("const bool sums = sums_out.buffer"):]
    need(order(draw_at, "vkCmdFillBuffer(cmd, sums_out.buffer", "full_barrier(", "vkCmdDispatch(cmd, x, y, z);", "memory_sums_slot(", "full_barrier(", "vkCmdCopyBuffer("),
         "the exposure's sums are not cleared right before their program and copied out right after it")
    need("if (early != 1) co_open = early == 2;" in native, "a frame's second wait forgets what the first owes")
    need(order(pay, "MKWVK_CO_OWED", "hos_vcore_away()", "MKWVK_CO_PAY", "hos_vcore_back()"), "the wait after the signal keeps the virtual core")
    signal = native[native.index("NV(nvnEventSignal) {"):]
    need(order(signal[:signal.index("\n}\n")], "rx_nvn_event_signal(e->gpu, v);", "co_signalled();"), "what is owed is paid before the signal")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="g++")
    a = ap.parse_args()
    vk = ROOT / "gpu" / "vk"
    replay, memory, draw = ((vk / n).read_text(encoding="utf-8") for n in ("vk_replay.cpp", "vk_memory.cpp", "vk_draw.cpp"))
    native = (ROOT / "host" / "nvn_native.c").read_text(encoding="utf-8")
    internal = (vk / "vk_internal.h").read_text(encoding="utf-8")
    check_source(replay, memory, draw, native, internal)
    waits = cut(replay, "struct {\n    std::atomic<uint64_t> owed{0};", "// ---- live textures' storage, by 4 KB page")
    waits = waits[:waits.rindex("    memory_co_log(frames);\n}\n") + len("    memory_co_log(frames);\n}\n")]
    with tempfile.TemporaryDirectory() as tmp:
        t = Path(tmp)
        look = internal[internal.index("inline BufferRef memory_co_bind(uint64_t gpu, uint64_t size, uint64_t align) {"):]
        (t / "co_bind.inc").write_text(look[:look.index("\n}\n") + 3], encoding="utf-8")

        def run(name, text):
            (t / "co_waits.inc").write_text(text, encoding="utf-8")
            exe = t / (name + (".exe" if sys.platform == "win32" else ""))
            subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-pthread", f"-I{t}", f"-I{vk}", str(ROOT / "tests" / "console_order_test.cpp"), "-o", str(exe)],
                           check=True)
            return subprocess.run([str(exe)], capture_output=True, text=True)

        r = run("right", waits)
        need(r.returncode == 0, "the waits:\n" + r.stdout + r.stderr)
        # (each broken on purpose: the run must say so)
        for what, old, new in (
            ("let on with the GPU still at a part that reads in place", "        if (!wait_recorded_part(part, 1000000000ull, &ok) || !ok) {", "        if (false) {"),
            ("let on with that part not known", "    if (!memory_co_tail_part(f, &part)) {", "    if (memory_co_tail_part(f, &part), false) {"),
            ("a frame's second wait pays for the first", "        if (f <= owed && co.owner.load(std::memory_order_relaxed) == co_self()) {", "        if (false) {"),
            ("let on with no signal due", "    if (!co_signal_due()) {", "    if (false) {"),
            ("let on before its frame is recorded", "    if (co_recorded.load(std::memory_order_acquire) < f) {", "    if (false) {"),
            ("any fence taken for a frame's", "        if (!co_fences.ends_frame(f)) return 0;", ""),
            ("the owed frame not waited for", "        for (int tries = 0; tries < 10 && !wait(f, 1000000000ull); tries++) {}", ""),
        ):
            need(waits.count(old) == 1, f"{what}: its line is gone")
            need(run("broken", waits.replace(old, new)).returncode != 0, f"broken on purpose and not found: {what}")
    print("ok: the frame loop in the console's order")


if __name__ == "__main__":
    main()
