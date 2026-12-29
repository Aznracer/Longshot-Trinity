"""gpu/vk/real_pressure.h (Longshot Trinity v1.0.5): the pools go by the console's free memory, not by the allowance alone; and that vk_texture.cpp asks it before they do."""
import argparse
import subprocess
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include "real_pressure.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) { printf("FAIL %d: %s\\n", __LINE__, #x); exit(1); } } while (0)
using namespace mkwvk::real_pressure;
constexpr uint64_t MB = 1ull << 20;
int main() {
    Level l;
    CHECK(l.of(2, 2000 * MB, false) == 0);                                   // (the allowance is past, and 2 GB are free: nothing is short)
    CHECK(l.of(2, 1450 * MB, false) == 0 && l.of(2, 1407 * MB, false) == 1); // (once easy, down to 1.4 GB)
    CHECK(l.of(2, 1450 * MB, false) == 1 && l.of(2, 1536 * MB, false) == 0); // (and again from 1.5 GB on: not to and fro)
    CHECK(l.of(2, 3000 * MB, true) == 1);                                    // (a warp takes it fast: half the pool goes)
    CHECK(l.of(2, 1088 * MB, false) == 1 && l.of(2, 1087 * MB, false) == 2 && l.of(2, 100 * MB, true) == 2);
    for (int counted = 0; counted <= 2; counted++)                           // (never more than the count itself asks)
        for (uint64_t room = 0; room < 4000; room += 50) CHECK(l.of(counted, room * MB, room % 100 != 0) <= counted);
    puts("PASS");
}
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default="g++")
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as t:
        src, exe = Path(t) / "t.cpp", Path(t) / "t"
        src.write_text(TEST.replace("\\\\n", "\\n"), encoding="utf-8")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "gpu" / "vk"), str(src), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    tex = (ROOT / "gpu" / "vk" / "vk_texture.cpp").read_text(encoding="utf-8")
    asks, sets, gives = tex.index("real.of(asked.level, free_now"), tex.index("pool_pressure = (uint8_t)asked.level;"), tex.index("asked.level ? account_ask(")
    assert asks < sets < gives, "the pools' level is set before the console's memory is asked"
    assert "compact.pressed = compact.pressed && free_now < real_pressure::kCalm;" in tex
    print("PASS: the pools go by the console's free memory")


if __name__ == "__main__":
    main()
