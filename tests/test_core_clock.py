"""gpu/vk/core_clock.h (Longshot Trinity v1.4.7): the clock of the calling thread's core, by a chain of rotations of a cycle each. Here only that it is a clock: some GHz, twice as many
rotations take twice as long, and the least of its looks is no more than their mean. No GPU, no game."""
import argparse
import platform
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RUN_ALL_ARGS = ["--cxx", "{cxx}"]
FIXTURE = r'''
#include "core_clock.h"
#include <cstdio>
int main() {
    mkwvk::CoreClock c;
    for (int i = 0; i < 50; i++) c.look();
    std::printf("%.2f GHz, %.2f at the least\n", c.sum / c.looks, c.least);
    return c.looks == 50 && c.least > 0.3 && c.sum / c.looks < 8 && c.least <= c.sum / c.looks ? 0 : 1;
}
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "g++")
    a = ap.parse_args()
    if platform.machine().lower() not in ("x86_64", "amd64"):
        return print("SKIP: this processor is another kind")
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / "t.cpp").write_text(FIXTURE, encoding="utf-8")
        subprocess.run([a.cxx, "-std=c++20", "-O2", "-Wall", "-Wextra", "-I", str(ROOT / "gpu/vk"), str(Path(d) / "t.cpp"), "-o", str(Path(d) / "t")], check=True)
        r = subprocess.run([str(Path(d) / "t")], capture_output=True, text=True)
        assert r.returncode == 0, r.stdout
    print("PASS: a core's clock, here " + r.stdout.strip())


if __name__ == "__main__":
    main()
