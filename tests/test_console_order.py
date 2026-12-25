"""The frame loop in the console's order (RX_VK_CONSOLE_ORDER; gpu/vk/console_order.h, gpu/vk/vk_replay.cpp, gpu/vk/vk_memory.cpp, host/nvn_native.c).

The game's main thread waits at a frame's end for the GPU to be done with the frame before, and only then signals the frame it has just handed
over. Here that wait ends once the frame before is recorded, and the rest of it comes right after the signal. The rules and the waits themselves
are compiled and run over a made-up GPU (tests/console_order_test.cpp). And the source, for what a run here does not show:
- a frame is said to be recorded only after its submit is made or held, on every way out of submit_recording;
- the pages the signal brings are looked at before its capture is taken, and a frame's binds end at its present's own recording;
- a bind whose real size is not known is never a copy, and a range the GPU writes is none either;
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


def check_source(replay, memory, draw, native):
    sub = replay[replay.index("void submit_recording(Recording& r"):replay.index("void part_submit(const PartSubmit& s) {")]
    need(order(sub, "post_part_submit({&r, signal.value", "co_note_recorded(whole);"), "a part handed to the recorder is said to be recorded before it is")
    need(order(sub, "~CoNote() { co_note_recorded(v); }", "std::lock_guard lk(dev.present_mu);"), "a frame may be said to be recorded with its submit not made")
    need(order(replay, "co_reset_take();\n", "memory_co_window();", "memory_take_capture(j.queue, completed());", "st_resume_captures++;"),
         "the signal's pages are not looked at before its capture is taken")
    need("memory_end_submission(r.cmd, r.part);\n        full_barrier(r.cmd);\n        memory_co_frame_end();" in replay, "a frame's binds do not end at its present's recording")
    need("s.vbuf[b].size ? geometry_bind(vb_addr, vb_size) : geometry_bind_at(vb_addr, vb_size)" in draw and "geometry_bind_at(d.ibuf, 4)" in draw,
         "a bind of no known size may be a copy")
    slow = memory[memory.index("BufferRef memory_co_bind_slow("):memory.index("void memory_co_log(double frames) {")]
    need(order(slow, "co_read_note(guest, size)", "co_pages->note(guest, size)", "if (!co_pages->hit(guest, size)) return {};", "memory_gpu_written(guest, size)",
               "stream_submitted("), "a range the GPU writes may be bound as a copy, or a bind goes unnoted")
    need("uniform_snapshot_on() || console_order_wanted()" in memory, "the GPU's writes are not noted for the copies")
    pay = native[native.index("static void co_signalled(void) {"):native.index("NV(nvnMemoryPoolInvalidateMappedRange)")]
    draw_at = draw[draw.index("const bool sums = sums_out.buffer"):]
    need(order(draw_at, "vkCmdFillBuffer(cmd, sums_out.buffer", "full_barrier(", "vkCmdDispatch(cmd, x, y, z);", "memory_sums_slot(", "full_barrier(", "vkCmdCopyBuffer("),
         "the exposure's sums are not cleared right before their program and copied out right after it")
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
    check_source(replay, memory, draw, native)
    waits = cut(replay, "struct {\n    std::atomic<uint64_t> owed{0};", "// ---- live textures' storage, by 4 KB page")
    waits = waits[:waits.rindex("    memory_co_log(frames);\n}\n") + len("    memory_co_log(frames);\n}\n")]
    internal = (vk / "vk_internal.h").read_text(encoding="utf-8")
    look = internal[internal.index("inline BufferRef memory_co_bind(uint64_t gpu, uint64_t size, uint64_t align) {"):]
    look = look[:look.index("\n}\n") + 3]
    with tempfile.TemporaryDirectory() as tmp:
        t = Path(tmp)
        (t / "co_bind.inc").write_text(look, encoding="utf-8")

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
            ("no wait for the last reader", "memory_co_reader_part(guest, size, v)", "uint64_t(0)"),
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
