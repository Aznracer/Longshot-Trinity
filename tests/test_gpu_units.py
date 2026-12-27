"""gpu/vk/gpu_units.h (Longshot Trinity v1.4.4, v1.4.5): the GPU's own speed, timed as the renderer starts, which of its units ran what, and what is tried where pixels have less of
it. The shaders' headers are made from their sources (--write makes them), both timed shaders do the 32 multiply-adds a turn the sum goes by and nothing else in the loop, the compute
one as many pixels as the pixel one, the sum names the units a known GPU has, the packets are the registers', and the notes keep away from what ended the game."""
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
NAMES = ("units.comp", "units.frag", "units_where.comp", "units_where.frag", "units_plane.vert", "units_plane.frag", "units_check.comp")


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
using namespace mkwvk::gpu_units;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
static Seen seen;
int main() {
    char line[512];
    // (a GPU of n units at f GHz takes kAdds / (64 n f) ns)
    for (double n : {36.0, 60.0, 32.0}) {
        const double ns = kAdds / (64 * n * 2.17);
        CHECK(units(ns, 2.17) > n - 0.01 && units(ns, 2.17) < n + 0.01);
    }
    CHECK(units(0, 2.17) == 0);
    const double took[3] = {kAdds / (64 * 60 * 2.17), kAdds / (64 * 45 * 2.17), kAdds / (64 * 32 * 2.17)};
    say(line, sizeof line, took);
    CHECK(std::strstr(line, "60.0, 45.0 and 32.0 compute units' worth at 2.17 GHz") && std::strlen(line) < 400);
    std::printf("%s\n", line);
    // (which units: 30 double units of four SIMDs in four arrays; pixels on the even SIMDs alone)
    for (uint32_t e = 0; e < 2; e++) for (uint32_t a = 0; a < 2; a++) for (uint32_t w = 0; w < (e && a ? 6u : 8u); w++) for (uint32_t k = 0; k < 4; k += 2) seen.unit[e << 10 | a << 8 | w << 2 | k] = 1920;
    seen.ticks = 60 * 500;   // (sixty waves at once for 5 microseconds of 10 ns)
    std::string all;
    int lines = 0;
    say_where(seen, "pixel shaders", 5000, 10, [&](const char* t) { all += t, all += "\n", lines++; });
    CHECK(lines == 5 && all.find("ran on 60 SIMDs of 30 double units (a PS5 Pro has 120 of 30), 60 waves at once") != std::string::npos);
    CHECK(all.find("engine 1 array 1: 0: 1920 0 1920 0 | 1: 1920 0 1920 0 | 2: 1920 0 1920 0 | 3: 1920 0 1920 0 | 4: 1920 0 1920 0 | 5: 1920 0 1920 0\n") != std::string::npos);
    // (the packets: SET_CONTEXT_REG of 0x2835C, SET_SH_REG of the pixel stage's masks and the others')
    uint32_t w[kMostWords];
    CHECK(words_of(kGuesses[0], w) == 3 && w[0] == 0xC0016900 && w[1] == 0xD7 && w[2] == 0x122000);
    CHECK(words_of({"", 0, true}, w) == 18 && w[0] == 0xC0017600 && w[1] == 7 && w[2] == 0x003FFFFF && w[4] == 1 && w[5] == 0xFFFF && w[7] == 0x46 && w[10] == 0x41 && w[13] == 0x107 && w[14] == 0xFFFF003F && w[16] == 0x101);
    CHECK(words_of({"", 0, false}, w) == 0);
    for (const Trial& t : kGuesses) {
        CHECK(words_of(t, w) <= kMostWords && (t.steering || t.masks));
        for (const Trial& o : kGuesses) CHECK(&o == &t || (std::strcmp(o.name, t.name) && (o.steering != t.steering || o.masks != t.masks)));
        CHECK(!std::strchr(t.name, ' ') && std::strcmp(t.name, "own"));
    }
    // (the notes)
    Notes n;
    CHECK(!n.tried("packers") && !n.fatal("packers") && !n.chosen("packers"));
    n.text = "began packers\n";
    CHECK(n.tried("packers") && n.fatal("packers") && !n.tried("packers-masks") && !n.fatal("packers-masks") && !n.tried("one-packer"));
    n.text += "ended packers 3100000 0\nuse packers\nrun packers\n";
    CHECK(!n.fatal("packers") && n.chosen("packers") && !n.chosen("packers-masks"));
    n.text += "run packers\n";
    CHECK(!n.fatal("packers"));
    n.text += "run packers\n";
    CHECK(n.fatal("packers") && !n.chosen("packers"));   // (three runs that did not last)
    n.text += "well packers\nrun packers\nrun packers\n";
    CHECK(!n.fatal("packers") && n.chosen("packers"));
    n.text += "began packers-masks\n";
    CHECK(n.fatal("packers-masks") && !n.fatal("packers") && n.chosen("packers"));   // (the game ended in the next one's trial: the best so far is known)
    n.text = "use one-packer\n";
    CHECK(n.chosen("one-packer") && !n.chosen("packers"));
    n.text = "began one-packer\nended one-packer 4000000 0\nuse one-packer\nbegan packers\nended packers 3000000 0\nuse packers\n";
    CHECK(n.chosen("packers") && !n.chosen("one-packer"));   // (the last)
    CHECK(better(6.0, 3.1, 0) && !better(6.0, 3.1, 1) && !better(6.0, 5.8, 0) && !better(6.0, 0, 0));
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
        want = (8, 1, 8) if name[:6] in ("units.", "units_") and ("plane" not in name and "check" not in name) else (0, 0, 0)
        assert (found, loops, inside) == want, "%s: %d multiply-adds of four, %d loops, %d in it" % (name, found, loops, inside)
    src = (ROOT / "gpu/vk/gpu_units.h").read_text(encoding="utf-8")
    assert "kAddsATurn = 32" in src and "vkCmdDispatch(cmd, kWide / 8, kHigh / 8, 1);" in src
    assert all("local_size_x = 8, local_size_y = 8" in (SHADERS / n).read_text(encoding="utf-8") for n in NAMES if n.endswith(".comp"))
    wide, high = (int(re.search(r"%s = (\d+)" % k, src).group(1)) for k in ("kWide", "kHigh"))
    assert wide % 8 == 0 and high % 8 == 0 and max(wide, high) < 4096   # (units_plane.frag's place)
    # (what is made is given back, whichever call fails)
    for made in re.findall(r"vkCreate(\w+?)s?\(dev\.device", src):
        made = {"GraphicsPipeline": "Pipeline", "ComputePipeline": "Pipeline"}.get(made, made)
        assert "vkDestroy%s(" % made in src, made
    assert src.count("vkAllocateMemory(") == 1 and src.count("vkFreeMemory(") == 2
    # (what the shaders write is what is read: the same words in all three)
    layout = "{ uint waves, ticks, bad, other; uint unit[4096]; }"
    assert layout in (SHADERS / "units_where.glsl").read_text(encoding="utf-8") and layout in (SHADERS / "units_check.comp").read_text(encoding="utf-8")
    assert "struct Seen { uint32_t waves, ticks, bad, other, unit[4096]; };" in src
    # (the driver's half: ps5/mesa-patches)
    patch = "".join(p.read_text(encoding="utf-8") for p in sorted((ROOT / "ps5/mesa-patches").glob("0007-*.patch")))
    assert "radv_ps5_set_state_words(const uint32_t *words, uint32_t count)" in patch and "#define RADV_PS5_STATE_WORDS 32" in patch and "constexpr uint32_t kMostWords = 32;" in src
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
