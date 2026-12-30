#!/usr/bin/env python3
"""The Christmas event's snow on the ground (gpu/vk/vk_snow.cpp, draw_snow.h; game/oot_snow.c): where it may lie (snow_shelter.h), its way into a shader
(coat_spirv.h, Longshot PC's), its block's shader, and what the game's draws pay for it while it is off.

  python3 tests/test_snow.py"""
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
read = lambda name: (ROOT / name).read_text(encoding="utf-8")


def run(source, *flags):
    cxx = shutil.which("clang++") or shutil.which("g++")
    with tempfile.TemporaryDirectory() as d:
        subprocess.run([cxx, "-std=c++20", "-O1", "-Wall", "-pthread", *flags, "-I", str(ROOT / "gpu/vk"), str(ROOT / "tests" / source), "-o", d + "/t"], check=True)
        r = subprocess.run([d + "/t", d], capture_output=True, text=True, timeout=300)
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), r.stdout + r.stderr


def test_where_it_lies():
    run("snow_shelter_test.cpp")


def test_a_shader_takes_it():
    run("coat_spirv_test.cpp")


def test_what_it_asks_of_the_game():
    """game/oot_snow.c's code, its includes taken out: the test has the game it runs on"""
    cc = shutil.which("clang") or shutil.which("gcc")
    with tempfile.TemporaryDirectory() as d:
        code = "\n".join(l for l in read("game/oot_snow.c").splitlines() if not l.startswith("#include"))
        Path(d, "oot_snow.c").write_text(code, encoding="utf-8")
        subprocess.run([cc, "-std=gnu11", "-O1", "-g", "-Wall", "-fsanitize=address,undefined", "-fno-sanitize=alignment", "-I", d, str(ROOT / "tests/oot_snow_test.c"), "-o", d + "/t", "-lm"], check=True)
        r = subprocess.run([d + "/t"], capture_output=True, text=True, timeout=60)
        assert r.returncode == 0 and r.stdout.endswith("OK\n"), r.stdout + r.stderr


def test_the_block_is_the_shaders():
    """The dispatch writes what coat_spirv.h's Block is, a copy a step, and reads the scene's camera where coat_view.h does"""
    comp, view, spirv, code = read("gpu/vk/shaders/snow_block.comp"), read("gpu/vk/coat_view.h"), read("gpu/vk/coat_spirv.h"), read("gpu/vk/vk_snow.cpp")
    fades = re.search(r"kFades = (\d+), kStride = (\d+)", comp)
    assert re.search(r"kFades = (\d+);", view).group(1) == fades.group(1) and "kSteps = %s;" % fades.group(1) in read("gpu/vk/vk_snow.h")
    assert int(re.search(r"kStride = (\d+);", code).group(1)) == 16 * int(fades.group(2))
    rows = re.findall(r"blocks\[at(?: \+ \d)?\] = good \? (\w+)", comp)
    fields = re.findall(r"float (\w+)\[4\];", re.search(r"struct Block \{(.*?)\};", spirv, re.S).group(1))
    assert fields == ["across", "down", "corner", "eye", "colour"] and rows == ["across", "down", "vec4", "eye", "lies"]
    assert "kSceneWords = 0x130 / 4" in view and "float c[76]" in comp and "kCamera = 0x130" in code


def test_off_it_costs_nothing():
    """Every way into it from a draw is behind the flag"""
    for name in ("gpu/vk/vk_draw.cpp", "gpu/vk/draw_runs.h"):
        text = read(name)
        for m in re.finditer(r"\bsnow_pipe\(\*", text):
            assert "if (snow::wanted()) [[unlikely]]" in text[max(0, m.start() - 420):m.start()], text[m.start() - 420:m.start()]
        for m in re.finditer(r"\bsnow_bind\(cmd", text):
            assert "if (snowed) [[unlikely]]" in text[m.start() - 40:m.start()]
    sites = read("game/sites.def")
    for site in ("physics.stepped", "physics.steppedOther", "actors.update"):
        assert 'HOS_SITE(%s, "%s")' % (site.replace(".", "_"), site) in sites, "off until the event wants it: no HOS_SITE_ENGINE"


def test_its_commands_go_through_the_recorder():
    """A file that records commands and does not include vk_work.h records around what the recorder's thread still holds: out of order"""
    known = {"gpu/vk/vk_coopmat.cpp", "gpu/vk/vk_imgui.cpp"}   # (a recording of its own before play; Dear ImGui, let in by the menu's boundary)
    for path in sorted((ROOT / "gpu/vk").glob("*.cpp")):
        text, name = path.read_text(encoding="utf-8"), path.relative_to(ROOT).as_posix()
        if name not in known and re.search(r"^[^/\n]*\bvkCmd[A-Z]\w+\(", text, re.M):
            assert '#include "vk_work.h"' in text, name
            last = max(m.start() for m in re.finditer(r'^#include "(?!host_shaders|shaders|end_times)', text, re.M))   # (end_times.h goes after it)
            assert name not in ("gpu/vk/vk_festive.cpp", "gpu/vk/vk_snow.cpp") or text[last:].startswith('#include "vk_work.h"'), name + ": after the others"


if __name__ == "__main__":
    for name, f in list(globals().items()):
        if name.startswith("test_"):
            f()
    print("OK")
