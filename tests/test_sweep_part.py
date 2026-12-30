"""gpu/vk/sweep_part.h: a hash map's old entries let go a few at a time. Compiled and run.

Every old entry goes and no other, never more than asked in a call; the round takes in every bucket and goes on from where
the last call stopped, in a map that shrinks to nothing or grows in between too; many entries in one bucket are taken over
several calls. The captures' page copies use it on every capture, and no loop over all of them is left there but the cap's.

    python -I -B tests/test_sweep_part.py [--cxx g++]
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include "vk/sweep_part.h"
#include <cstdio>
#include <memory>
#include <unordered_map>
static int failed;
#define CHECK(x) do { if (!(x)) printf("FAIL %d: %s\n", __LINE__, #x), failed = 1; } while (0)
struct Page { std::unique_ptr<char[]> b; uint64_t seq = 0; };
struct OneBucket { size_t operator()(uint32_t) const { return 7; } };
int main() {
    using mkwvk::SweepPart;
    std::unordered_map<uint32_t, Page> map;
    for (uint32_t p = 0; p < 20000; p++) map[p * 7].b = std::make_unique<char[]>(16), map[p * 7].seq = p % 4 ? 1 : 1000;
    SweepPart s;
    int calls = 0, gone = 0;
    const auto old = [](const Page& p) { return p.seq + 256 < 1000; };
    const auto let_go = [&](uint32_t k) { map.erase(k); };
    for (; gone < 15000 && calls < 100000; calls++) {
        const int n = s.run(map, 512, 40, old, let_go);
        CHECK(n <= 40);
        gone += n;
    }
    CHECK(gone == 15000 && map.size() == 5000 && calls >= 375 && calls < 1000);
    for (const auto& [k, p] : map) CHECK(p.seq == 1000);
    /* nothing old: the round goes on and lets nothing go; a map that grew: every old one goes all the same */
    for (int i = 0; i < 200; i++) CHECK(!s.run(map, 512, 40, old, let_go));
    for (uint32_t p = 0; p < 60000; p++) map[1000000 + p].seq = 2;
    for (gone = calls = 0; gone < 60000 && calls < 10000; calls++) gone += s.run(map, 512, 40, old, let_go);
    CHECK(gone == 60000 && map.size() == 5000);
    /* one long bucket, over several calls */
    std::unordered_map<uint32_t, Page, OneBucket> one;
    for (uint32_t p = 0; p < 100; p++) one[p].seq = p < 95 ? 1 : 1000;
    SweepPart t;
    int most = 0;
    for (gone = calls = 0; gone < 95 && calls < 1000; calls++) {
        const int n = t.run(one, 1000000, 10, old, [&](uint32_t k) { one.erase(k); });
        most = n > most ? n : most, gone += n;
    }
    CHECK(gone == 95 && one.size() == 5 && most == 10);
    std::unordered_map<uint32_t, Page> none;
    CHECK(!t.run(none, 512, 40, old, [](uint32_t) {}));
    return failed;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX", "g++"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as td:
        src, exe = Path(td) / "t.cpp", Path(td) / "t"
        src.write_text(TEST, encoding="utf-8")
        subprocess.run([args.cxx, "-std=c++20", "-O1", "-g", "-fsanitize=address,undefined", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "gpu"), str(src), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    memory = (ROOT / "gpu/vk/vk_memory.cpp").read_text(encoding="utf-8")
    assert "sweep.run(shadow, 512, 40," in memory and memory.count("for (auto it = shadow.begin(); it != shadow.end();)") == 1
    print("test_sweep_part: OK")


if __name__ == "__main__":
    main()
