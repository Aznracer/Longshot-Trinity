#!/usr/bin/env python3
"""The Christmas event (gpu/vk/vk_festive.cpp, ps5/christmas): its embedded shaders are their sources', its pack reads whole, and what it goes by
(gpu/vk/festive_pack.h, tests/festive_pack_test.cpp).

  python3 tests/test_festive.py [--write]     (--write: the shaders' headers made again)"""
import hashlib
import lzma
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SHADERS = ROOT / "gpu/vk/shaders"
STAGES = ("festive.vert", "festive.frag", "festive.comp", "snow_block.comp")


def check_shaders(write=False):
    glslang = shutil.which("glslangValidator")
    for name in STAGES:
        source, header = SHADERS / name, SHADERS / (name.replace(".", "_").removesuffix("_comp" if name.startswith("snow") else "") + "_spv.h")
        options = ["-V", "--target-env", "vulkan1.3", "--vn", header.name.upper()[:-2]]
        notice = f"// {source.name} sha256 {hashlib.sha256(source.read_bytes()).hexdigest()} (tests/test_festive.py --write: glslangValidator {' '.join(options)})"
        if write:
            with tempfile.TemporaryDirectory() as d:
                subprocess.run([glslang, *options, "-o", d + "/x.h", str(source)], check=True, capture_output=True)
                header.write_text(notice + "\n" + Path(d, "x.h").read_text(encoding="utf-8"), encoding="utf-8")
        assert header.read_text(encoding="utf-8").split("\n", 1)[0] == notice, f"{header.name} is not {source.name}'s: python3 tests/test_festive.py --write"


def test_the_shaders():
    check_shaders()


def test_what_the_gpu_reads():
    """The shader's structs are the pack's sizes, its bindings the renderer's"""
    vert = (SHADERS / "festive.vert").read_text(encoding="utf-8")
    code = (ROOT / "gpu/vk/vk_festive.cpp").read_text(encoding="utf-8")
    head = (ROOT / "gpu/vk/festive_pack.h").read_text(encoding="utf-8")
    vec4s = lambda name: sum(len(m.split(",")) for m in re.findall(r"vec4 ([^;]+);", re.search(r"struct %s \{(.*?)\n\};" % name, vert, re.S).group(1)))
    each = [int(x) for x in re.search(r"kEach\[SECTIONS\] = \{([^}]*)\}", head).group(1).split(",")]
    assert vec4s("Instance") * 16 == each[2] and vec4s("Room") * 16 == each[5]
    push = re.search(r"uniform P \{(.*?)\} pc;", vert, re.S).group(1)
    frag = re.search(r"uniform P \{(.*?)\} pc;", (SHADERS / "festive.frag").read_text(encoding="utf-8"), re.S).group(1)
    assert re.findall(r"(u?vec4) (\w+);", push) == re.findall(r"(u?vec4) (\w+);", frag) == [("vec4", "size"), ("vec4", "weather"), ("uvec4", "rooms")]
    assert "static_assert(sizeof(Push) == 48)" in code


def test_the_pack():
    cxx = shutil.which("clang++") or shutil.which("g++")
    with tempfile.TemporaryDirectory() as d:
        Path(d, "christmas.pack").write_bytes(lzma.decompress((ROOT / "ps5/christmas/christmas.pack.xz").read_bytes()))
        subprocess.run([cxx, "-std=c++20", "-O2", "-Wall", "-Werror", "-I", str(ROOT / "gpu/vk"), str(ROOT / "tests/festive_pack_test.cpp"), "-o", d + "/t"], check=True)
        r = subprocess.run([d + "/t", d + "/christmas.pack"], capture_output=True, text=True, timeout=60)
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), r.stdout + r.stderr


def test_off_it_costs_nothing():
    """Every way into it is behind the flag, and what the game's HUD and frame generation go by comes after it"""
    draw = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
    for call in ("festive::note_scene_draw(", "festive::note_output("):
        for at in (m.start() for m in re.finditer(re.escape(call), draw)):
            assert "festive::wanted()" in draw[max(0, at - 200):at], draw[at - 200:at]
    finish = re.search(r"static void finish_upscale_picture\(.*?\n\}", draw, re.S).group(0)
    assert finish.index("festive::draw(") < finish.index("framegen_hud_before(")


if __name__ == "__main__":
    if "--write" in sys.argv:
        check_shaders(True)
    for name, f in list(globals().items()):
        if name.startswith("test_"):
            f()
    print("OK")
