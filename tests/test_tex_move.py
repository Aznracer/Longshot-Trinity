#!/usr/bin/env python3
"""A texture the game's heap compaction moves keeps its image (Longshot Trinity v0.8.76, from PC Longshot #4485: gpu/vk/tex_move.h,
RX_VK_TEX_MOVES). tests/tex_move/ holds PC's checks; the renderer's and the host's own functions are cut into them here, and each
rule broken on purpose (MUTANTS) has to be found. Then this port's own part, moved_notes: what is noted of a texture by its address
(to come back whole after a release while memory was short) goes along. And the wiring: the jobs, the table, the game's five sites."""
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HERE = ROOT / "tests/tex_move"
sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import between, block  # noqa: E402

MUTANTS = [
    ("tm_memory", "the replay's collection is not told to the moves", "        move_watches.taken(pages, n);\n", ""),
    ("tm_memory", "a capture's pages are not told to the moves", "    move_watches.taken(*pages, n);\n", ""),
    ("tm_memory", "a page the captures take, written since, is stamped without its bytes",
     "in_capture.in(guest) ? host->gpu_ptr(guest, &avail) : nullptr", "nullptr"),
    ("tm_memory", "the marks the line took are kept from a submission before it",
     "    memory_moves_stamp();   // (longshot, RX_VK_TEX_MOVES: the marks the game's thread took)\n", ""),
    ("tm_memory", "the copies' marks outside the captures are left", "    moves_copied.push_back({to, to + size});\n", ""),
    ("tm_memory", "a write at the old place uncollected at the move's turn is not seen",
     "return !host->page_written || host->page_written(p) != 0;", "return false;"),
    ("tm_memory", "the old place is watched only from the new address on", "    move_watches.copying(from, size);\n",
     "    move_watches = {}, move_watches.copying(0x10aa000000ull, 1ull << 37);\n"),
    ("tm_texture", "a write at the new place is ignored", "f.written_new = since.new_place, ", ""),
    ("tm_texture", "a write at the old place is ignored",
     "f.written = since.old_place || memory_written_since(x.guest, x.guest_size, x.upload_gen);", ""),
    ("tm_texture", "a drawn texture stays listed by its old address", "vw_forget(*x), x->vw_listed = false;", ""),
    ("tm_texture", "a GPU buffer's write into it is ignored", " || gpu_wrote_into(x) != 0;", ";"),
    ("tm_texture", "an empty image goes along", "x.uploaded && !x.image_empty && ", "x.uploaded && "),
    ("tm_texture", "the draws' resolved views are not told", "        gone_note(x->id);", "        "),
    ("tm_texture", "the image is still listed by its old address", "                by_gpu.erase(e);\n                break;\n", "                break;\n"),
    ("tm_texture", "the new place does not join the captures", "        note_in_captures(*x);", "        "),
    ("tm_texture", "the game's copy counts as a write", "        x->upload_gen = memory_generation();\n", ""),
    ("tm_texture", "the notes by address stay behind", "    moved_notes(t, from);\n", ""),
    ("tm_replay", "the marks of the game's copies are not taken first", "    memory_capture_moves();\n", "    captures.push_back({});\n"),
    ("tm_replay", "the line takes every mark, as a submit does", "    memory_capture_moves();\n", "    memory_capture_submit();\n"),
    ("tm_replay", "the marks no capture takes are not taken", "    memory_moves_take();   // (those no capture takes)\n", ""),
]
HOST_MUTANTS = [
    ("nvn_storage_moving", "a move the renderer does not follow counts", "moving_n = follows ? size : 0;", "moving_n = size;"),
    ("nvn_storage_moving", "a write that ends past the new place is left unmarked", " && n <= moving_n - (gpu - moving_to);", ";"),
    ("nvn_gpu_write", "a moved texture's own storage is marked written", "        if (d != s || !rx_nvn_storage_moving_to(gpu, k)) {", "        {"),
    ("nvn_gpu_write", "a texture that does not move is left unmarked too", "d != s || !rx_nvn_storage_moving_to(gpu, k)", "d != s"),
    ("nvn_gpu_write", "a write from other memory is not marked", "            HOS_WRITTEN(d, (size_t)k);\n", ""),
]

NOTES = r'''
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
struct nvn_tex { uint64_t gpu; struct { uint32_t width, height, format; } d; };
std::mutex from_memory_mu, restored_mu;
std::unordered_map<uint64_t, uint64_t> evicted_from_memory;
std::unordered_set<uint64_t> restored_keys, carried_keys, carried_whole;
KEY
NOTES_CUT
int main() {
    const uint64_t a = 0x10aa400000ull, b = 0x1140400000ull, c = 0x10aa100000ull;
    nvn_tex t{b, {512, 512, 0x49}};
    const auto key = [&](uint64_t at) { return evicted_key(at, 512, 512, 0x49); };
    carried_keys = {key(a), 7}, carried_whole = {key(a)}, restored_keys = {key(a)}, evicted_from_memory = {{key(a), 4096}, {9, 9}};
    moved_notes(&t, a);   // (into the work area)
    t.gpu = c;
    moved_notes(&t, b);   // (and to its new place)
    bool ok = carried_keys == std::unordered_set<uint64_t>{key(c), 7} && carried_whole == std::unordered_set<uint64_t>{key(c)} &&
              restored_keys == std::unordered_set<uint64_t>{key(c)} && evicted_from_memory.size() == 2 && evicted_from_memory[key(c)] == 4096;
    nvn_tex other{b, {256, 256, 0x49}};   // (another size at the same place: not this one's)
    moved_notes(&other, c);
    ok = ok && carried_keys.count(key(c)) && evicted_from_memory.count(key(c));
    puts(ok ? "the notes went along" : "the notes did not go along");
    return !ok;
}
'''


def cuts():
    read = lambda p: (ROOT / p).read_text(encoding="utf-8")
    mem, tx, rp, be, nv = (read(p) for p in ("gpu/vk/vk_memory.cpp", "gpu/vk/vk_texture.cpp", "gpu/vk/vk_replay.cpp", "host/rx_backend.c", "host/nvn_native.c"))
    join = lambda t, names: "\n".join(block(t, n) for n in names) + "\n"
    return {
        "tm_memory": join(mem, ["void memory_collect_written() {", "uint64_t memory_generation() {", "void memory_move_copying(", "void memory_moves_places(", "void memory_moves_take(",
                                "void memory_moves_stamp(", "uint64_t memory_move_open(", "tex_move::Watches::Written memory_move_close(", "int64_t capture_scan("]),
        "tm_written": join(mem, ["bool memory_written_since("]),
        "tm_texture": join(tx, ["void texture_drop(Texture* o) {", "void moves_log() {", "void texture_moved(const nvn_tex* t"]),
        "tm_replay": between(rp, "thread_local tex_move::Moving tex_moving;", "uint64_t fence();\n") +
                     join(rp, ["void storage_moves_of() {", "void texture_move_queued(const nvn_tex* t, uint64_t from, const tex_move::Place& p) {"]),
        "nvn_storage_moving": between(be, "static _Thread_local uint64_t moving_to, moving_n;", "void rx_nvn_program_released("),
        "nvn_gpu_write": join(nv, ["int nvn_gpu_write("]),
        "key": block(tx, "uint64_t evicted_key("), "notes": block(tx, "void moved_notes("),
    }


def run(tmp, name, source, parts, change=None):
    """The check built over the cuts (one of them changed) and run: its exit code and what it said"""
    d = Path(tmp) / name
    (d / "cut").mkdir(parents=True)
    for cut, text in parts.items():
        if change and change[0] == cut:
            assert text.count(change[2]) == 1, f"{change[1]}: its line is there {text.count(change[2])} times"
            text = text.replace(change[2], change[3])
        (d / "cut" / (cut + ".inc")).write_text(text, encoding="utf-8")
    src, exe = Path(source), d / "check"
    cmd = ["cc", "-std=gnu11", "-O2"] if src.suffix == ".c" else ["c++", "-std=c++20", "-O1"]
    b = subprocess.run(cmd + ["-w", "-I", str(d), "-I", str(HERE), "-I", str(ROOT), "-I", str(ROOT / "gpu/vk"), str(src), "-o", str(exe), "-pthread"],
                       capture_output=True, text=True)
    if b.returncode:
        return None, b.stderr[:3000]   # (not built)
    try:
        p = subprocess.run([str(exe)], capture_output=True, text=True, timeout=300)
    except subprocess.TimeoutExpired:
        return 124, "it did not end"
    return p.returncode, (p.stdout + p.stderr)[-1500:]


def wiring():
    rp = (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8")
    for line in ("case JOB_MOVES_LINE: {", "case JOB_TEXTURE_MOVED: return do_texture_moved(&j.tex, j.move_from, j.move_watch);", "case JOB_REGISTER_SAMPLER: sampler_job(j); break;", "    tex_moves_released(t);\n",
                 "t.nvn_storage_copying = storage_copying_of;", "t.nvn_storage_moves = storage_moves_of;", "t.nvn_storage_moving = storage_moving_of;"):
        assert line in rp, line
    tx = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    keys = [between(block(tx, f), "    Key k{};", e) for f, e in (("Key texture_key(", "    return k;"), ("Texture* texture_get(const nvn_tex* t, bool for_sampling) {", "    Texture* tex;"))]
    assert keys[0] == keys[1], "texture_get and texture_key make different keys"
    sites = (ROOT / "game/sites/sites.toml").read_text(encoding="utf-8")
    table = (ROOT / "game/sites.def").read_text(encoding="utf-8")
    at = "".join(p.read_text(encoding="utf-8") for p in (ROOT / "game/sites").glob("*/locations.toml"))
    for n in ("CopyOut", "CopyBack", "Publish", "Move", "Made"):
        assert f'name = "texture.compact{n}"' in sites and f'name = "texture.compact{n}"' in at and f'"texture.compact{n}"' in table, n


def main():
    wiring()
    parts, bad = cuts(), 0
    with tempfile.TemporaryDirectory() as tmp:
        notes = Path(tmp) / "notes.cpp"
        notes.write_text(NOTES.replace("NOTES_CUT", parts["notes"]).replace("KEY", parts["key"], 1), encoding="utf-8")
        todo = [("tex_move", HERE / "tex_move.cpp", None), ("tex_move_renderer", HERE / "tex_move_renderer.cpp", None),
                ("gpu_write_in_place", HERE / "gpu_write_in_place.c", None), ("moved_notes", notes, None)]
        todo += [(f"m{i}", HERE / "tex_move_renderer.cpp", m) for i, m in enumerate(MUTANTS)]
        todo += [(f"h{i}", HERE / "gpu_write_in_place.c", m) for i, m in enumerate(HOST_MUTANTS)]
        with ThreadPoolExecutor(2) as pool:
            for (name, _, m), (rc, out) in zip(todo, pool.map(lambda t: run(tmp, t[0], t[1], parts, t[2]), todo)):
                good = rc == 0 if m is None else rc not in (0, None)   # (a crash finds it too)
                if m is None or not good:
                    print(f"{name if m is None else 'broken on purpose: ' + m[1]}: {'ok' if good else 'FAILED'} ({rc})\n{out}")
                bad += not good
    print(f"{len(MUTANTS) + len(HOST_MUTANTS)} rules broken on purpose; {bad} failures in all")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
