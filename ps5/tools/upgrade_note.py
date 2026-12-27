#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Aznracer (Longshot Trinity)
"""RELEASE_NOTES.md's Upgrading section: what a player replaces on the console, read from what changed since an earlier version.

    python3 ps5/tools/upgrade_note.py <the earlier version's tag or commit>

eboot.bin changes with every version. The prepared shaders (cache/ and radv-shader-cache/) stay good while the shader translator's
stamp (ps5/pylib/translator_files.py), the driver's revision and compiler and the program cache's format are the same."""
import io
import os
import re
import subprocess
import sys
import tarfile
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "ps5", "pylib"))
import translator_files  # noqa: E402
FOLDER = "/data/homebrew/PPSA99198/"


def git(*args, text=True):
    return subprocess.run(["git", "-C", ROOT, *args], check=True, capture_output=True, text=text).stdout


def facts(ref):
    with tempfile.TemporaryDirectory() as d:
        tarfile.open(fileobj=io.BytesIO(git("archive", ref, "gpu/vk", "ps5/sce_sys", "ps5/builder", "ps5/mesa-patches", "VERSION", text=False))).extractall(d, filter="data")
        def read(*p):
            with open(os.path.join(d, *p), encoding="utf-8") as f:
                return f.read()
        kit = read("ps5", "builder", "build_kit.sh")
        rev = lambda name: re.search("^%s=(.*)$" % name, kit, re.M).group(1)
        patches = os.path.join(d, "ps5", "mesa-patches")
        # (a driver patch that changes the code it makes, not only how it talks to the console; one that touches the compiler and changes none says so)
        compiler = [f for f in sorted(os.listdir(patches)) if f.endswith(".patch") for text in [read("ps5", "mesa-patches", f)]
                    if re.search(r"^\+\+\+ b/src/(amd/compiler|amd/common|compiler)/", text, re.M) and not re.search(r"^Compiled shaders: the same\.$", text[:text.index("\ndiff ")], re.M)]
        return read("VERSION").strip(), {
            "shaders": (translator_files.stamp(os.path.join(d, "gpu", "vk")), rev("MESA_REV"), [read("ps5", "mesa-patches", f) for f in compiler],
                        re.findall(r"^constexpr uint32_t kDiskMagic.*$", read("gpu", "vk", "vk_progcache.cpp"), re.M)),
            "image.bin": git("rev-parse", ref + ":builder/crates/image"),
            "sce_sys/": git("rev-parse", ref + ":ps5/sce_sys"),
            "longshot_shaders.bin": git("rev-parse", ref + ":ps5/builder/shader_lists.py"),
            "sce_module/": git("ls-tree", ref, "ps5/deps/PS5_Vulkan"),
            "framegen/": rev("MIHAWKGEN_REV"),
        }


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    version, before = facts(sys.argv[1])
    _, now = facts("HEAD")
    changed = [k for k in now if now[k] != before[k]]
    files = ["eboot.bin"] + [k for k in changed if k != "shaders"]
    print("**Upgrading from %s or later**" % version)
    print("- Build with this version's builder. Close the game, then copy %s from the folder it made to `%s` on the PS5, in place of the old one%s"
          % (" and ".join("`%s`" % f for f in files) if len(files) > 1 else "only `eboot.bin`", FOLDER, "s" if len(files) > 1 else ""))
    if "shaders" in changed:
        print("- The shaders changed. Either tick **Prepare shaders on this computer** before you build (PS5 Pro), then copy `cache/` and "
              "`radv-shader-cache/` to `%s` too, in place of the old ones; or copy nothing more, and the PS5 makes them at its next start, "
              "about an hour" % FOLDER)
    else:
        print("- Keep your shaders: they have not changed. Leave `cache/` and `radv-shader-cache/` where they are")
    print("- Your saves (`user/`) and settings stay as they are")


if __name__ == "__main__":
    main()
