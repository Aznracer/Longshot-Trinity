"""gpu/vk/gpu_units.h (Longshot Trinity v1.4.4): the GPU's own speed, timed as the renderer starts. The shaders' headers are made from their sources (--write makes them), both
shaders do the 32 multiply-adds a turn the sum goes by and nothing else in the loop, the compute one as many pixels as the pixel one, and the sum names the units a known GPU has."""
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


def header(name):
    text = (SHADERS / ("units_%s_spv.h" % name)).read_text(encoding="utf-8")
    return text, [int(w, 16) for w in re.findall(r"0x[0-9a-fA-F]{8}", text[text.index("{"):])]


def write(glslang):
    for name in ("comp", "frag"):
        with tempfile.TemporaryDirectory() as d:
            out = Path(d) / "o.h"
            array = "UNITS_%s_SPV" % name.upper()
            subprocess.run([glslang, "-V", "--target-env", "vulkan1.3", "--vn", array, "-o", str(out), str(SHADERS / ("units." + name))], check=True, capture_output=True)
            sha = hashlib.sha256((SHADERS / ("units." + name)).read_bytes()).hexdigest()
            (SHADERS / ("units_%s_spv.h" % name)).write_text("// units.%s sha256 %s (tests/test_gpu_units.py --write: glslangValidator -V --target-env vulkan1.3 --vn %s)\n%s" % (name, sha, array, out.read_text()), encoding="utf-8")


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
using namespace mkwvk::gpu_units;
int main() {
    char line[512];
    // (a GPU of n units at f GHz takes kAdds / (64 n f) ns)
    for (double n : {36.0, 60.0, 32.0}) {
        const double ns = kAdds / (64 * n * 2.17);
        if (units(ns, 2.17) < n - 0.01 || units(ns, 2.17) > n + 0.01) return 1;
    }
    if (units(0, 2.17) != 0) return 2;
    say(line, sizeof line, kAdds / (64 * 60 * 2.17), kAdds / (64 * 32 * 2.17));
    if (!std::strstr(line, "60.0 and 32.0 compute units' worth at 2.17 GHz") || std::strlen(line) > 400) return 3;
    std::printf("%s\n", line);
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
    for name in ("comp", "frag"):
        text, words = header(name)
        sha = hashlib.sha256((SHADERS / ("units." + name)).read_bytes()).hexdigest()
        assert sha in text.split("\n")[0], "units.%s changed: tests/test_gpu_units.py --write" % name
        assert words[0] == 0x07230203
        found, loops, inside = adds(words)
        assert (found, loops, inside) == (8, 1, 8), "units.%s: %d multiply-adds of four, %d loops, %d in it" % (name, found, loops, inside)
    src = (ROOT / "gpu/vk/gpu_units.h").read_text(encoding="utf-8")
    assert "kAddsATurn = 32" in src and "vkCmdDispatch(cmd, kWide / 8, kHigh / 8, 1);" in src and "local_size_x = 8, local_size_y = 8" in (SHADERS / "units.comp").read_text(encoding="utf-8")
    wide, high = (int(re.search(r"%s = (\d+)" % k, src).group(1)) for k in ("kWide", "kHigh"))
    assert wide % 8 == 0 and high % 8 == 0
    # (what is made is given back, whichever call fails)
    for made in re.findall(r"vkCreate(\w+?)s?\(dev\.device", src):
        made = {"GraphicsPipeline": "Pipeline", "ComputePipeline": "Pipeline"}.get(made, made)
        assert "vkDestroy%s(" % made in src, made
    assert src.count("vkAllocateMemory(") == src.count("vkFreeMemory(") == 1
    main_cpp = (ROOT / "gpu/vk/vk_main.cpp").read_text(encoding="utf-8")
    assert main_cpp.count("gpu_units::at_start();") == 1 and "vk_work.h" not in main_cpp, "the commands are Vulkan's own there"
    with tempfile.TemporaryDirectory() as d:
        (Path(d) / "t.cpp").write_text(FIXTURE, encoding="utf-8")
        exe = Path(d) / ("t.exe" if sys.platform == "win32" else "t")
        subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-I", str(ROOT / "gpu/vk"), str(Path(d) / "t.cpp"), "-o", str(exe)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        assert r.returncode == 0, "the sum (%d): %s" % (r.returncode, r.stdout)
        print(r.stdout.strip())
    print("PASS: the GPU's own speed")


if __name__ == "__main__":
    main()
