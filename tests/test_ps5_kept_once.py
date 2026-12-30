#!/usr/bin/env python3
"""ps5/mesa-patches/0008-kept-once.patch: what the driver kept twice, and the title's side of the pipeline cache's entries that stay in their
file (gpu/vk/pcache_entries.h, tests/pcache_entries_test.cpp)."""
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PATCH = (ROOT / "ps5/mesa-patches/0008-kept-once.patch").read_text(encoding="utf-8")
HEAD = (ROOT / "gpu/vk/pcache_entries.h").read_text(encoding="utf-8")
DRAW = (ROOT / "gpu/vk/vk_draw.cpp").read_text(encoding="utf-8")
BROKEN = {
    "an entry changed since taken for the same": ("copy(at, data, n) && mark_of(data, n) == mark", "copy(at, data, n)"),
    "the view's place asked after it went": ("void end() { first_ = 0; }", "void end() {}"),
    "bytes past the file's end": ("|| n > size_ - (p - first)) return 0", ") return 0"),
    "another file of the same size": ("            std::memcmp(last, static_cast<const uint8_t*>(data) + size - n, n)) {\n", "            false) {\n"),
}


def test_the_entries():
    cxx = shutil.which("clang++") or shutil.which("g++")
    with tempfile.TemporaryDirectory() as d:
        def run(name, head):
            at = Path(d) / name.replace(" ", "_").replace("'", "")
            at.mkdir()
            (at / "pcache_entries.h").write_text(head, encoding="utf-8")
            shutil.copy(ROOT / "tests/pcache_entries_test.cpp", at / "t.cpp")
            subprocess.run([cxx, "-std=c++20", "-O2", "-Wall", "-I", str(at), str(at / "t.cpp"), "-o", str(at / "t"), "-pthread"], check=True)
            return subprocess.run([str(at / "t"), str(at)], capture_output=True, text=True, timeout=120)
        good = run("good", HEAD)
        assert good.returncode == 0 and good.stdout.endswith("OK\n"), good.stdout
        for name, (a, b) in BROKEN.items():
            assert HEAD.count(a) == 1, name
            assert run(name, HEAD.replace(a, b)).returncode != 0, name


def test_both_sides_say_the_same():
    """The driver's struct and the title's declaration of it: the same members in the same order"""
    def members(text):
        body = re.search(r"struct vk_pipeline_cache_file \{(.*?)\};", text, re.S).group(1)
        return re.sub(r"\s+", "", re.sub(r"\b(data|size|mark|at)\b(?=[,)])", "", body.replace("+", "")))
    assert members(PATCH) == members(DRAW)
    assert 'extern "C" struct vk_pipeline_cache_file vk_pipeline_cache_file __attribute__((weak));' in DRAW
    assert "+struct vk_pipeline_cache_file vk_pipeline_cache_file;\n" in PATCH


def test_the_view_goes_last():
    """at() is asked only while the file's view is there: the scope ends before the view's owner is let go"""
    init = DRAW[DRAW.index("void pcache_init() {"):]
    stay, made, end = init.index("PcacheEntriesStay stay(data, pcache_path)"), init.index("vkCreatePipelineCache("), init.index("data = {};")
    assert stay < made < end and "\n    }\n" in init[made:end]


def test_the_patch():
    assert "without changing the driver's build id" in PATCH
    files = re.findall(r"^\+\+\+ b/(.*)$", PATCH, re.M)
    assert not [f for f in files if "/compiler/" in f], files      # (no compiled shader changes: prepared ones stay)
    assert re.search(r"^\+   if \(device->shader_use_invisible_vram\) \{\n\+      shader->code = calloc", PATCH, re.M)


if __name__ == "__main__":
    for name, test in list(globals().items()):
        if name.startswith("test_"):
            test()
    print("PASS")
