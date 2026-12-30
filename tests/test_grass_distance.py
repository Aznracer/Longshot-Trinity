"""The Grass distance row (gpu/vk/menu/detail.cpp) and the reach it gives (gpu/vk/vk_menu.cpp rx_grass_reach) agree: as many
choices on the row as labels in tx_grass_distance and reaches in rx_grass_reach's table, Game's the first at 1x, the default
(vk_menu.h) one of them. A game-free C check runs the hook that makes the reach (game/oot_grass.c, tests/oot_grass_test.c), and
nothing in the renderer changes it a second time.

    python -I -B tests/test_grass_distance.py
"""
from pathlib import Path
import argparse
import os
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"
MENU = (VK / "menu" / "detail.cpp").read_text(encoding="utf-8")
ROWS = (VK / "vk_menu.cpp").read_text(encoding="utf-8")
HEADER = (VK / "vk_menu.h").read_text(encoding="utf-8")
RUN_ALL_ARGS = ["--cxx", "{cxx}"]
CXX = os.environ.get("CXX", "g++")


class GrassDistance(unittest.TestCase):
    def test_row_labels_and_reaches_agree(self):
        row = re.search(r'\.row\(\{\.key = "grass_distance",\s*\.label = "Grass distance",'
                        r'.*?\.value = &opts\.grass_distance,\s*\.lo = (\d+),\s*\.hi = (\d+),'
                        r'.*?\.text = \[\]\(int v\) \{ return std::string\(tx_grass_distance\(v\)\); \}', MENU, re.S)
        self.assertTrue(row, "no Grass distance row")
        lo, hi = int(row.group(1)), int(row.group(2))
        labels = re.search(r'const char\* tx_grass_distance\(int v\) \{\s*static const char\* t\[\] = \{([^}]*)\}', MENU)
        reaches = re.search(r'float rx_grass_reach\(void\) \{.*?static const float times\[\] = \{([^}]*)\}', ROWS, re.S)
        self.assertTrue(labels and reaches)
        n_labels = len(re.findall(r'"[^"]*"', labels.group(1)))
        times = [float(x.strip().rstrip("f")) for x in reaches.group(1).split(",")]
        self.assertEqual(lo, 0)
        self.assertEqual(hi + 1, n_labels)
        self.assertEqual(hi + 1, len(times))
        self.assertEqual(times[0], 1.0, "Game's is the game's own reach")
        self.assertEqual(times, sorted(times))
        default = int(re.search(r'int grass_distance = (\d+);', HEADER).group(1))
        self.assertTrue(lo <= default <= hi)

    def test_the_hook(self):
        code = (ROOT / "game" / "oot_grass.c").read_text(encoding="utf-8")
        cc = shutil.which("clang") or shutil.which("gcc") or shutil.which("cc")
        with tempfile.TemporaryDirectory() as tmp:
            Path(tmp, "oot_grass.c").write_text("\n".join(l for l in code.splitlines() if not l.startswith("#include")), encoding="utf-8")
            subprocess.run([cc, "-std=gnu11", "-O1", "-Wall", "-Werror", "-I", tmp, str(ROOT / "tests" / "oot_grass_test.c"), "-o", str(Path(tmp, "t")), "-lm"], check=True)
            self.assertEqual(subprocess.run([str(Path(tmp, "t"))], capture_output=True, text=True).stdout, "OK\n")

    def test_made_once(self):
        """The renderer no longer changes the words in some programs' copies: they would be scaled twice there"""
        for f in [*VK.glob("*.cpp"), *VK.glob("*.h")]:
            self.assertNotRegex(f.read_text(encoding="utf-8", errors="replace"), r"grass_patch|grass_words|ub_prog_key", f.name)
        self.assertIn('HOS_SITE(foliage_grassReach, "foliage.grassReach")', (ROOT / "game" / "sites.def").read_text(encoding="utf-8"))
        self.assertIn("hos_oot_grass_update();", (ROOT / "game" / "oot_tools.c").read_text(encoding="utf-8"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default=CXX)
    args, rest = parser.parse_known_args()
    CXX = args.cxx
    unittest.main(argv=[__file__, *rest])
