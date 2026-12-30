"""A program's kept variants read one by one for a pick (gpu/vk/vk_progcache.cpp load_until_decided, gpu/vk/vk_draw.cpp program_pick_decides), against all of them read at its first pick:
over random lists of kept variants, noted ones, failed ones, ones that do not read, textures and picks, each pick ends at the same variant, and what is never needed is never read. Variants
of the code with one of its questions left out are caught. No GPU, no game."""
import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from srccut import block  # noqa: E402

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
BROKEN = {
    "the variant what is bound asks for": ("return !m->skip && memo_answers_hold(*s, p, *m, registrations_generation());", "return true;"),
    "one still being translated": ("if (!p.ready.load(std::memory_order_acquire) || p.failed || p.answers.empty()) return true;", "if (p.failed || p.answers.empty()) return true;"),
    "the other kind of mesh stages": ("if (!(all_fallback ? p.fallback && !p.mesh : no_fallback && p.mesh && !p.fallback)) return false;", ""),
    "an answer that names nothing": ("return !m->skip && ", "return "),
    "the file's order": ("d = it->second.front();\n            it->second.erase(it->second.begin());", "d = it->second.back();\n            it->second.pop_back();"),
    "going on past one that does not fit": ("decided = program_pick_decides(*variants[asked]);", "decided = true;"),
}
FIXTURE = r"""
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
struct NvnState { int bound = 0; };
struct Program { std::atomic<bool> ready{true}; bool failed = false, mesh = false, fallback = false; std::vector<int> answers; int id = 0; bool skip = false; };
struct DiskRecord { int64_t at = 0; size_t size = 0; uint32_t kind = 0; };
struct MemoAnswers { bool skip; };
struct { bool mesh_fallback = false, task_mesh_fallback = false; } dev;
thread_local const NvnState* pick_for = nullptr;
int memo_mode = 1;
int prog_memo_mode() { return memo_mode; }
bool fits(int variant_answer, int bound) { return bound % 7 == 0 || variant_answer == bound; }   // (nothing bound: any variant)
std::map<const Program*, MemoAnswers> memos;
const MemoAnswers* memo_answers_of(const Program& p) { CHECK(p.ready); return &(memos[&p] = {p.skip}); }
bool memo_answers_hold(const NvnState& s, const Program& p, const MemoAnswers& m, uint64_t) { CHECK(!m.skip); return fits(p.answers[0], s.bound); }
uint64_t registrations_generation() { return 1; }
bool env_on(const char*) { return false; } int env_on_or(const char*, int v) { return v; }
std::mutex disk_mu; FILE* disk_in = nullptr;
std::unordered_map<uint64_t, std::vector<DiskRecord>> disk_records, disk_taken;
struct { std::atomic<int64_t> play_left{0}; } census;
int64_t st_cache_hits = 0, reads = 0;
#define PROF_EXACT() (void)0
struct File { Program made; bool reads; };
std::vector<File*> file;
std::unique_ptr<Program> copy_of(int64_t at) { const Program& f = file[(size_t)at]->made; auto p = std::make_unique<Program>(); p->failed = f.failed, p->mesh = f.mesh, p->fallback = f.fallback, p->answers = f.answers, p->id = f.id, p->skip = f.skip; return p; }
std::unique_ptr<Program> program_cache_read_light(FILE*, std::mutex*, uint64_t, const DiskRecord& d) { if (d.at % 3 == 0) return nullptr; reads++; return file[(size_t)d.at]->reads ? copy_of(d.at) : nullptr; }
void program_cache_read(FILE*, std::mutex*, uint64_t, const std::vector<DiskRecord>& recs, std::vector<std::unique_ptr<Program>>& to) { for (auto& d : recs) { reads++; if (file[(size_t)d.at]->reads) to.push_back(copy_of(d.at)); } }
#include "cut.inc"
/// The pick, as program_pick and mesh_program_locked have it: the variant's number; -1 none (a new one is translated); -2 nothing drawn
int pick(const NvnState& s, const std::vector<std::unique_ptr<Program>>& list, bool mesh_kind) {
    for (auto& p : list) {
        if (mesh_kind && (p->fallback != dev.mesh_fallback || p->mesh == dev.mesh_fallback)) continue;
        if (!p->ready) return p->id;
        if (p->failed) return -2;
        if (p->answers.empty() || fits(p->answers[0], s.bound)) return p->id;
    }
    return -1;
}
int main() {
    std::mt19937 rng(20261226);
    const auto under = [&](uint32_t n) { return (int)(rng() % n); };
    int64_t whole = 0, one = 0, picks = 0;
    for (int round = 0; round < 60000; round++) {
        const uint64_t key = (uint64_t)round + 1;
        const bool mesh = under(5) == 0;
        dev.mesh_fallback = under(2), dev.task_mesh_fallback = false;
        memo_mode = under(40) != 0;
        file.clear();
        std::vector<std::unique_ptr<File>> store;
        std::vector<std::unique_ptr<Program>> all, list;
        for (int n = 1 + under(9), i = 0; i < n; i++) {
            store.push_back(std::make_unique<File>());
            File& f = *store.back();
            file.push_back(&f);
            f.reads = under(20) != 0;
            f.made.id = i, f.made.failed = under(30) == 0, f.made.skip = under(40) == 0;
            if (under(12)) f.made.answers = {1 + under(12)};
            if (mesh) f.made.fallback = dev.mesh_fallback, f.made.mesh = !dev.mesh_fallback;
            if (mesh && under(15) == 0) f.made.fallback ^= 1, f.made.mesh ^= 1;
            const DiskRecord d{(int64_t)i, 1, (uint32_t)(under(6) == 0)};
            if (under(3) == 0 && f.reads) all.push_back(copy_of(i)), list.push_back(copy_of(i));   // (read at the program's create call)
            else disk_records[key].push_back(d);
        }
        if (under(8) == 0 && !list.empty()) list[0]->ready = false, all[0]->ready = false;
        // all the rest at the first pick, as it was
        for (auto& d : disk_records[key]) { const int64_t r = reads; if (file[(size_t)d.at]->reads) all.push_back(copy_of(d.at)); reads = r, whole++; }
        if (disk_records[key].empty()) disk_records.erase(key);
        const int64_t before = reads;
        for (int k = 1 + under(5); k; k--) {
            NvnState s{under(14)};
            const bool known = under(10) != 0;
            pick_for = known ? &s : nullptr;
            load_until_decided(key, list);
            CHECK(pick(s, list, mesh) == pick(s, all, mesh));
            picks++;
        }
        one += reads - before;
        disk_records.erase(key), memos.clear();
    }
    printf("%lld picks; read %lld of the %lld that were read before; %lld left at a first use\n", (long long)picks, (long long)one, (long long)whole, (long long)census.play_left.load());
    CHECK(one < whole * 3 / 4 && census.play_left > 1000);
    puts("OK");
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    a = ap.parse_args()
    cache = (ROOT / "gpu/vk/vk_progcache.cpp").read_text(encoding="utf-8")
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    memo = (ROOT / "gpu/vk/prog_memo.h").read_text(encoding="utf-8")
    shader = (ROOT / "gpu/vk/vk_shader.cpp").read_text(encoding="utf-8")
    load = block(cache, "void program_cache_load(uint64_t key,")
    assert load.index("programs_load_wait(key);") < load.index("load_until_decided(key, variants)") < load.index("disk_records.find(key)"), "what the create call queued is there first"
    assert memo.index("const PickFor picking(s);") < memo.index("const Program* p = program_for(s, kind, color_types);"), "the pick is said before it is made"
    # (the two loops that pick, which program_pick_decides goes by)
    assert "        if (!p->ready.load(std::memory_order_acquire)) return p.get();   // (being translated)\n        if (p->failed) return nullptr;\n        if (still_valid(s, *p)) {\n            codes_slim(s.prog.serial);\n            return p.get();\n        }\n" in shader
    assert "        if (p->fallback != fallback || p->mesh == fallback) continue;\n        if (!p->ready.load(std::memory_order_acquire)) return p.get();\n" in shader
    cut = block(draw, "bool program_pick_decides(const Program& p) {") + "\n" + block(cache, "void load_until_decided(")

    def run(d, name, change=None):
        w = Path(d) / name
        w.mkdir()
        t = cut
        if change:
            assert t.count(change[0]) == 1, "%s: %r is there %d times" % (name, change[0], t.count(change[0]))
            t = t.replace(*change)
        (w / "cut.inc").write_text(t, encoding="utf-8")
        (w / "t.cpp").write_text(FIXTURE, encoding="utf-8")
        exe = w / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-w", "-I", str(w), str(w / "t.cpp"), "-o", str(exe)], check=True)
        return subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)

    with tempfile.TemporaryDirectory() as d:
        r = run(d, "good")
        print(r.stdout[-600:], end="")
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), "a pick ends at another variant"
        missed = [name for i, (name, change) in enumerate(BROKEN.items()) if run(d, "broken%d" % i, change).returncode == 0]
        assert not missed, "not caught: " + ", ".join(missed)
    print("PASS: kept variants one by one, and %d broken variants caught" % len(BROKEN))


if __name__ == "__main__":
    main()
