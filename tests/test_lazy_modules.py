"""The console's packed shader modules (gpu/vk/vk_lazy_modules.cpp): a stage read from the program cache keeps its SPIR-V packed
behind a stand-in, and a pipeline build makes the driver's module for the call.

(Longshot Trinity: after tests/test_lazy_modules.py of Grapnel Shot Next by hypnotiqphil, GPL-3.0.)

Checked: the file's own code on a stand-in driver that stops at a handle it did not make (lazy_modules_test.cpp), with zstd:
nothing packed before the install, off with RX_VK_LAZY_MODULES=0 and on a PC, on with =1, in the heap and in memory of its own;
and that the renderer installs it right after the driver's functions are loaded and gives the stages their modules through it, but
none whose identifier the driver is asked for. No game or GPU is needed.
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tests"))
from srccut import between, block   # noqa: E402


def need(ok, why):
    if not ok:
        raise SystemExit("FAIL: " + why)


def check_source():
    read = lambda n: (ROOT / "gpu/vk" / n).read_text(encoding="utf-8")
    main, texture, cache = read("vk_main.cpp"), read("vk_texture.cpp"), read("vk_progcache.cpp")
    need(main.count("lazy_modules_install();") == 1, "vk_main.cpp does not put the packed modules' functions in place, once")
    after = main[main.index("load_device(dev.device);"):main.index("lazy_modules_install();")]
    need(after.count(";") == 1, "vk_main.cpp: something between load_device and lazy_modules_install could keep the driver's own functions")
    need("if (frame_no % 600 == 0)" in texture[:texture.index("lazy_modules_report();")], "vk_texture.cpp does not report the packed modules")
    need("st.module = lazy_module(spirv, key);" in block(cache, "void program_cache_read(FILE* in"), "a program read does not keep its code packed")
    need("made[i] = lazy_module(spirv, prog.key);" in block(cache, "bool program_cache_complete_graphics("), "modules made again are not packed")
    whole = block(cache, "bool complete_from(")
    need("st.module = make_module(spirv, p.key, busy);" in whole and "lazy_module(" not in whole and cache.count("module_id_learned(") == 1,
         "a module whose identifier the driver is asked for may be a stand-in")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cxx", default="g++")
    args = ap.parse_args()
    check_source()
    lazy = between((ROOT / "gpu/vk/vk_lazy_modules.cpp").read_text(encoding="utf-8"), "// ---- lazy modules: begin", "// ---- lazy modules: end ----")
    grace = "constexpr std::chrono::seconds kGrace{10};"
    need(lazy.count(grace) == 1, "the packings' grace is not where this check shortens it")
    zbic = ROOT / "third_party/zbic"
    with tempfile.TemporaryDirectory(prefix="lazy-modules-") as tmp:
        folder = Path(tmp).resolve()
        (folder / "lazy_modules.inc").write_text(lazy.replace(grace, grace.replace("{10}", "{1}")), encoding="utf-8")
        zstd = folder / "zstd.o"
        subprocess.run([args.cxx, "-x", "c", "-O1", "-I" + str(zbic), "-c", str(zbic / "zstd.c"), "-o", str(zstd)], check=True, cwd=folder)
        for sanitize in ("", "address,undefined", "thread") if shutil.which("clang++") or "clang" in args.cxx else ("",):
            exe = folder / "lazy-modules.exe"
            extra = ["-fsanitize=" + sanitize, "-g"] if sanitize else []
            subprocess.run([args.cxx, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", *extra, "-pthread",
                            "-I" + str(folder), "-I" + str(zbic), str(ROOT / "tests/lazy_modules_test.cpp"), str(zstd), "-o", str(exe)],
                           check=True, cwd=folder)
            keep = {k: v for k, v in os.environ.items() if not k.startswith("RX_VK_")}
            for mode, env in (("off", {}), ("off", {"RX_VK_LAZY_MODULES": "0"}), ("on", {"RX_VK_LAZY_MODULES": "1"}),
                              ("on", {"RX_VK_LAZY_MODULES": "1", "RX_VK_PACK_FLEX": "1"})):
                if sanitize and "RX_VK_PACK_FLEX" in env:   # (the sanitizers keep the addresses the store asks for to themselves)
                    continue
                ran = subprocess.run([str(exe), mode], capture_output=True, text=True, timeout=60, env={**keep, **env, "ASAN_OPTIONS": "detect_leaks=0"})
                need(ran.returncode == 0, "%s, %s: %s%s" % (mode, env, ran.stdout, ran.stderr[-1500:]))
                if not sanitize:
                    print("%s: %s" % (" ".join("%s=%s" % e for e in env.items()) or "nothing set", ran.stdout.strip()))


if __name__ == "__main__":
    main()
