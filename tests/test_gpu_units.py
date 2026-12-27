"""gpu/vk/gpu_units.h (Longshot Trinity v1.4.4 to v1.4.6): the GPU's own speed, timed as the renderer starts, and which of its units ran what. The shaders' headers are made from their
sources (--write makes them), both shaders do the 32 multiply-adds a turn the sum goes by in either loop and nothing else, the compute one as many pixels as the pixel one, the sum names
the units a known GPU has, and what the waves say is read as it was written."""
import argparse
import hashlib
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHADERS = ROOT / "gpu/vk/shaders"
NAMES = ("units_where.comp", "units_where.frag")


def file_of(name):
    return SHADERS / (name.replace(".", "_") + "_spv.h")


def sha_of(name):
    text = (SHADERS / name).read_bytes()
    for more in re.findall(rb'#include "([^"]+)"', text):
        text += (SHADERS / more.decode()).read_bytes()
    return hashlib.sha256(text).hexdigest()


def header(name):
    text = file_of(name).read_text(encoding="utf-8")
    return text, [int(w, 16) for w in re.findall(r"0x[0-9a-fA-F]{8}", text[text.index("{"):])]


def write(glslang):
    for name in NAMES:
        with tempfile.TemporaryDirectory() as d:
            out = Path(d) / "o.h"
            array = name.replace(".", "_").upper() + "_SPV"
            subprocess.run([glslang, "-V", "--target-env", "vulkan1.3", "--vn", array, "-o", str(out), str(SHADERS / name)], check=True, capture_output=True)
            file_of(name).write_text("// %s sha256 %s (tests/test_gpu_units.py --write: glslangValidator -V --target-env vulkan1.3 --vn %s)\n%s" % (name, sha_of(name), array, out.read_text()), encoding="utf-8")


def adds(words):
    """The vec4 multiply-adds of a module (OpExtInst Fma, GLSL.std.450's 50), and whether they are all in one loop"""
    at, found, loops, inside = 5, 0, 0, 0
    while at < len(words):
        n, op = words[at] >> 16, words[at] & 0xffff
        if op == 246: loops += 1        # OpLoopMerge
        if op == 12 and words[at + 4] == 50: found += 1; inside += loops
        at += n
    return found, loops, inside


FIXTURE = r'''
#define GPU_UNITS_TEST
#include "gpu_units.h"
#include <cstring>
#include <string>
using namespace mkwvk::gpu_units;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\\n", __LINE__, #x); return 1; } } while (0)
static Seen seen;
int main() {
    char line[900];
    // (a GPU of n units at f GHz takes kAdds / (64 n f) ns)
    for (double n : {36.0, 60.0, 32.0}) {
        const double ns = kAdds / (64 * n * 2.17);
        CHECK(units(ns, 2.17) > n - 0.01 && units(ns, 2.17) < n + 0.01);
    }
    CHECK(units(0, 2.17) == 0);
    double took[2][kWays];
    for (int k = 0; k < 2; k++) for (int w = 0; w < kWays; w++) took[k][w] = kAdds / (64 * (60 - 4 * w - 20 * k) * 2.17);
    CHECK(say(line, sizeof line, took) < (int)sizeof line && std::strstr(line, "compute shaders in waves of 64 ") && std::strstr(line, " (60.0), with short instructions ") && std::strstr(line, " (28.0)"));
    std::printf("%s\\n", line);
    CHECK(computes(kCompute64) && computes(kCompute32) && !computes(kPixels64) && !computes(kPixels32) && lanes_of(kCompute64) == 64 && lanes_of(kCompute32) == 32 && lanes_of(kPixels64) == 64 && lanes_of(kPixels32) == 32);
    // (30 double units of four SIMDs in four arrays, on the even SIMDs alone; sixty waves of 32 lanes at once for 5 microseconds of 10 ns, at 2 GHz)
    for (uint32_t e = 0; e < 2; e++) for (uint32_t a = 0; a < 2; a++) for (uint32_t w = 0; w < (e && a ? 6u : 8u); w++) for (uint32_t k = 0; k < 4; k += 2) seen.unit[e << 10 | a << 8 | w << 2 | k] = 1920;
    seen.waves = 60, seen.lanes = 60 * 32, seen.ticks = 60 * 500, seen.clocks = 60 * 10000 / 64;
    CHECK(say_way(line, sizeof line, "pixels", seen, 5000, 10) < 320);
    std::printf("%s\\n", line);
    CHECK(std::strstr(line, "pixels: 60 waves of 32.0 lanes at work, on 60 SIMDs of 30 double units (a PS5 Pro has 120 of 30), 60 at once, 5.0 us each; 2.00 GHz by its own clock"));
    seen.clocks = 0;
    say_way(line, sizeof line, "pixels", seen, 5000, 10);
    CHECK(std::strstr(line, "its own clock says nothing"));
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=shutil.which("clang++") or shutil.which("g++") or "c++")
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--glslang", default=shutil.which("glslangValidator"))
    a = ap.parse_args()
    if a.write:
        write(a.glslang)
    for name in NAMES:
        text, words = header(name)
        assert sha_of(name) in text.split("\n")[0], "%s changed: tests/test_gpu_units.py --write" % name
        assert words[0] == 0x07230203
        found, loops, inside = adds(words)
        assert (found, loops) == (16, 2), "%s: %d multiply-adds of four, %d loops" % (name, found, loops)   # (eight in each)
    src = (ROOT / "gpu/vk/gpu_units.h").read_text(encoding="utf-8")
    assert "kAddsATurn = 32" in src and "vkCmdDispatch(cmd, kWide / 8, kHigh / 8, 1);" in src
    assert all("local_size_x = 8, local_size_y = 8" in (SHADERS / n).read_text(encoding="utf-8") for n in NAMES if n.endswith(".comp"))
    wide, high = (int(re.search(r"%s = (\d+)" % k, src).group(1)) for k in ("kWide", "kHigh"))
    assert wide % 8 == 0 and high % 8 == 0
    # (what is made is given back, whichever call fails)
    for made in re.findall(r"vkCreate(\w+?)s?\(dev\.device", src):
        made = {"GraphicsPipeline": "Pipeline", "ComputePipeline": "Pipeline"}.get(made, made)
        assert "vkDestroy%s(" % made in src, made
    assert src.count("vkAllocateMemory(") == 1 and src.count("vkFreeMemory(") == 2
    # (what the shaders write is what is read)
    glsl = (SHADERS / "units_where.glsl").read_text(encoding="utf-8")
    assert "{ uint waves, lanes, ticks, clocks; uint unit[4096]; }" in glsl and "struct Seen { uint32_t waves, lanes, ticks, clocks, unit[4096]; };" in src
    assert ">> 6);" in glsl and "s.clocks * 64.0 / time" in src
    main_cpp = (ROOT / "gpu/vk/vk_main.cpp").read_text(encoding="utf-8")
    assert main_cpp.count("gpu_units::at_start();") == 1 and "vk_work.h" not in main_cpp, "the commands are Vulkan's own there"
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / "t.cpp").write_text(FIXTURE, encoding="utf-8")
        exe = Path(d) / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-I", str(ROOT / "gpu/vk"), str(Path(d) / "t.cpp"), "-o", str(exe), "-pthread"], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        assert r.returncode == 0, "the sum (%d): %s" % (r.returncode, r.stdout)
        print(r.stdout.strip())
    print("PASS: the GPU's own speed")


if __name__ == "__main__":
    main()
