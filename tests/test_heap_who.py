"""gpu/vk/heap_who.h: who holds the heap, from one block noted in each 256 KB a thread asks for. Compiled and run against a plain model.

What is held now is known by asker and in all; a block freed is taken off once, one never noted costs nothing; a full table loses what it can't keep and
says how much; threads at once lose nothing. And the test build alone has the rest (vk_heap_who.cpp).

    python -I -B tests/test_heap_who.py [--cxx g++]
"""
import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include "heap_who.h"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <thread>
#include <vector>
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)
using namespace mkwvk::heap_who;
constinit Table table, small, crowd;
int main() {
    // a thread's pace: what the noted blocks stand for is what was asked for, but for less than one step
    Pace pace;
    std::mt19937 rng(7);
    int64_t asked = 0, stood = 0;
    for (int i = 0; i < 200000; i++) {
        const size_t n = i % 997 == 0 ? 3 << 20 : 16 + rng() % 4000;
        asked += (int64_t)n;
        stood += pace.step(n);
        CHECK(asked - stood >= 0 && asked - stood < kEvery + 1);
    }
    // four threads on one count, and each on what its stack gives it: what they stand for is still what was asked for
    constinit static Paces paces;
    std::atomic<int64_t> all_asked{0}, all_stood{0};
    std::vector<std::thread> askers;
    for (int k = 0; k < 4; k++)
        askers.emplace_back([&, k] {
            std::mt19937 r(k);
            int64_t a = 0, s = 0;
            for (int i = 0; i < 300000; i++) {
                const size_t n = 16 + r() % 3000;
                a += (int64_t)n, s += paces.step(i % 2 ? 0 : (uintptr_t)&r, n);
            }
            all_asked += a, all_stood += s;
        });
    for (auto& t : askers) t.join();
    CHECK(all_asked - all_stood >= 0 && all_asked - all_stood <= 5 * kEvery);
    // the table against a plain model
    struct B { int64_t bytes; int who; };
    std::map<void*, B> held;
    std::map<int, int64_t> by;
    int64_t all = 0;
    for (int i = 0; i < 300000; i++) {
        void* p = (void*)(uintptr_t)(0x100000 + 16 * (rng() % 60000));
        const auto it = held.find(p);
        if (it != held.end()) {
            table.gone(p);
            by[it->second.who] -= it->second.bytes, all -= it->second.bytes;
            held.erase(it);
        } else if (rng() % 4 == 0) {
            table.gone(p);   // (one never noted)
        } else {
            const int who = 1 + (int)(rng() % 500);
            const int64_t bytes = kEvery * (1 + rng() % 3);
            uintptr_t pc[kDepth] = {(uintptr_t)who, 5, (uintptr_t)who * 3};
            table.note(p, bytes, pc);
            held[p] = {bytes, who}, by[who] += bytes, all += bytes;
        }
        if (i % 20000 == 0) CHECK(table.bytes() == all && table.blocks() == (int64_t)held.size() && table.lost() == 0);
    }
    static Stack top[40];
    const int n = table.top(top, 40);
    CHECK(n == 40);
    std::vector<int64_t> want;
    for (const auto& [w, b] : by) want.push_back(b);
    std::sort(want.rbegin(), want.rend());
    for (int i = 0; i < n; i++) CHECK(top[i].bytes == want[i] && by[(int)top[i].pc[0]] == top[i].bytes && top[i].pc[2] == top[i].pc[0] * 3 && top[i].blocks > 0);
    for (const auto& [p, b] : held) table.gone(p);
    CHECK(table.bytes() == 0 && table.blocks() == 0 && table.top(top, 40) == 0);
    // more blocks than it has room for: what is not kept is said, and freeing what was not kept takes nothing off
    uintptr_t one[kDepth] = {9};
    for (uintptr_t i = 0; i < Table::kBlocks + 100; i++) small.note((void*)(16 + i * 16), kEvery, one);
    CHECK(small.blocks() == (int64_t)Table::kBlocks && small.lost() == 100 * kEvery);
    for (uintptr_t i = 0; i < Table::kBlocks + 100; i++) small.gone((void*)(16 + i * 16));
    CHECK(small.blocks() == 0 && small.bytes() == 0);
    // four threads at once, each its own blocks
    std::vector<std::thread> t;
    for (int k = 0; k < 4; k++)
        t.emplace_back([k] {
            uintptr_t pc[kDepth] = {(uintptr_t)(100 + k)};
            for (int round = 0; round < 30; round++) {
                for (uintptr_t i = 0; i < 2000; i++) crowd.note((void*)(((uintptr_t)(k + 1) << 32) + i * 16), kEvery, pc);
                for (uintptr_t i = round == 29 ? 1000 : 0; i < 2000; i++) crowd.gone((void*)(((uintptr_t)(k + 1) << 32) + i * 16));
            }
        });
    for (auto& x : t) x.join();
    CHECK(crowd.blocks() == 4000 && crowd.bytes() == 4000 * kEvery && crowd.lost() == 0 && crowd.top(top, 40) == 4);
    puts("OK");
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="g++")
    args = ap.parse_args()
    with tempfile.TemporaryDirectory() as td:
        src, exe = Path(td) / "t.cpp", Path(td) / "t"
        src.write_text(TEST, encoding="utf-8")
        subprocess.run([args.cxx, "-std=c++20", "-O2", "-Wall", "-pthread", "-I", str(ROOT / "gpu/vk"), str(src), "-o", str(exe)], check=True)
        out = subprocess.run([str(exe)], capture_output=True, text=True)
        if out.returncode or out.stdout.strip() != "OK":
            sys.exit("test_heap_who: " + (out.stdout + out.stderr))
    text = (ROOT / "gpu/vk/vk_heap_who.cpp").read_text(encoding="utf-8")
    code = "\n".join(line.split("//")[0] for line in (text + (ROOT / "gpu/vk/heap_who.h").read_text(encoding="utf-8")).splitlines())
    assert "thread_local" not in code and "_Thread_local" not in code, "the console's thread-local storage is emulated: its first look asks the heap, which looks at it"
    link = (ROOT / "ps5/tools/link.sh").read_text(encoding="utf-8")
    assert "#if defined(__PROSPERO__) && !defined(__linux__) && TRINITY_TEST_BUILD && TRINITY_TEST_HEAP " in text, "a release has the heap alone"
    assert "'^#define TRINITY_TEST_BUILD 1$'" in link and "'^#define TRINITY_TEST_HEAP 1$'" in link, "a release's link puts nothing between"
    names = "malloc calloc memalign realloc free"
    assert "for name in %s; do" % names in link
    # (and the kit's link, which is a player's: ps5/builder/pipeline.py)
    kit = (ROOT / "ps5/builder/make_kit.py").read_text(encoding="utf-8")
    assert 'flags["flags"] += heap_who_wraps()\n' in kit, "the kit's link leaves the sampler out"
    cut = kit[kit.index("def heap_who_wraps():"):]
    for made in ((1, 1), (0, 1), (1, 0)):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "host").mkdir()
            (Path(td) / "host/test_build.h").write_text("#define TRINITY_TEST_BUILD %d\n#define TRINITY_TEST_HEAP %d\n" % made, encoding="utf-8")
            space = {"os": os, "ROOT": td}
            exec(cut[:cut.index("\n\n\n")], space)
            assert space["heap_who_wraps"]() == (["--wrap=ps5_heap_" + n for n in names.split()] if made == (1, 1) else []), made
    for name in names.split():
        assert "__wrap_ps5_heap_%s(" % name in text and "__real_ps5_heap_%s(" % name in text, name
    for name in ("free", "realloc"):
        body = text[text.index("__wrap_ps5_heap_%s(" % name):]
        assert body.index("table.gone(p);") < body.index("__real_ps5_heap_%s(p" % name), "%s: a block is freed before it is taken off: another thread may have it by then" % name
    print("test_heap_who: OK")


if __name__ == "__main__":
    main()
