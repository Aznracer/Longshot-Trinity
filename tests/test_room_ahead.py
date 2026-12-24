"""gpu/vk/room_ahead.h: near its memory floor the title makes no image that would close it, and shows no picture without its scene.

Checked: the rules themselves (room_ahead_test.cpp), and that every image create() asks for goes through them. No GPU is needed.
"""
import argparse
import subprocess
import sys
import tempfile
from pathlib import Path

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
ap = argparse.ArgumentParser(description=__doc__)
ap.add_argument("--cxx", default="g++")
a = ap.parse_args()
t = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
made = t[t.index("    } else if (in_textures && create_image"):]
made = made[:made.index("        return nullptr;")]
if made.count("create_image_room(ci,") != 4 or "create_image(ci," in made:
    sys.exit("FAIL: vk_texture.cpp create() makes an image without looking at the memory")
if "if (present_not_shown(t, trial.native_generation)) return;" not in (ROOT / "gpu/vk/vk_replay.cpp").read_text(encoding="utf-8"):
    sys.exit("FAIL: do_present shows a picture without its render targets")
with tempfile.TemporaryDirectory(prefix="room-ahead-") as d:
    exe = str(Path(d) / "room-ahead")
    subprocess.run([a.cxx, "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "gpu/vk"), str(ROOT / "tests/room_ahead_test.cpp"),
                    "-o", exe], check=True)
    sys.exit(subprocess.run([exe]).returncode)
