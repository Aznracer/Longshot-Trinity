"""host/ps5/env_menu.h: a row changed in the game's menu goes over longshot_env.txt's line from then on. Compiled and run.

The file's lines were set at every start over the menu's choice. The menu writes down which line it went over and what it
said; a line edited since counts again. Also: every row the console's environment holds has its variable's name in the menu,
and the values the file ships with are ones those rows have.

    python -I -B tests/test_ps5_env_menu.py [--cc gcc]
"""
import argparse
import os
import re
from pathlib import Path
import subprocess
import tempfile

RUN_ALL_ARGS = ["--cc", "{cc}"]
ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include "ps5/env_menu.h"
#include <stdlib.h>
static int failed;
#define CHECK(x) ((x) ? (void)0 : (void)(printf("FAIL %d: %s\n", __LINE__, #x), failed = 1))
int main(int argc, char **argv) {
    (void)argc;
    static EnvMenu m, back;
    env_menu_read(&m, argv[1]);
    CHECK(m.n == 0 && !env_menu_over(&m, "HOS_OUTPUT_RES", "2560x1440"));
    CHECK(env_menu_take(&m, "HOS_OUTPUT_RES", "2560x1440") && env_menu_take(&m, "RX_VK_SHARPNESS", "70"));
    CHECK(!env_menu_take(&m, "RX_VK_SHARPNESS", "70"));   /* (known: no write at every press) */
    CHECK(env_menu_write(&m, argv[1]));
    env_menu_read(&back, argv[1]);
    CHECK(back.n == 2 && env_menu_over(&back, "HOS_OUTPUT_RES", "2560x1440") && env_menu_over(&back, "RX_VK_SHARPNESS", "70"));
    CHECK(!env_menu_over(&back, "RX_VK_SHARPNESS", "50"));   /* (the line edited since: it counts) */
    CHECK(!env_menu_over(&back, "RX_VK_SHARP", "70"));
    CHECK(env_menu_take(&back, "HOS_OUTPUT_RES", "1920x1080"));   /* (longshot_env_remote.txt's may differ: both are gone over) */
    CHECK(env_menu_over(&back, "HOS_OUTPUT_RES", "2560x1440") && env_menu_over(&back, "HOS_OUTPUT_RES", "1920x1080"));
    char name[80];
    for (int i = 0; i < 100; i++) snprintf(name, sizeof name, "HOS_%d", i), CHECK(env_menu_take(&back, name, "1"));
    CHECK(back.n == ENV_MENU_MOST && env_menu_over(&back, "HOS_99", "1") && !env_menu_over(&back, "HOS_0", "1"));
    memset(name, 'A', 79), name[79] = 0;
    CHECK(!env_menu_take(&back, name, "1") && !env_menu_take(&back, "HOS_X", name) && !env_menu_take(&back, "HOS_X", "a\nb"));
    CHECK(!env_menu_write(&back, "/nowhere/at/all"));
    CHECK(env_menu_fps_row(60) == 0 && env_menu_fps_row(30) == -1 && env_menu_fps_row(120) == 2 && env_menu_fps_row(1000) == 6 && env_menu_fps_row(40) == ENV_MENU_NO_ROW);
    CHECK(env_menu_aniso_row(16) == 4 && env_menu_aniso_row(0) == 0 && env_menu_aniso_row(3) == ENV_MENU_NO_ROW);
    CHECK(env_menu_grass_row(1) == 0 && env_menu_grass_row(4) == 3 && env_menu_grass_row(1.5) == ENV_MENU_NO_ROW);
    return failed;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as td:
        src, exe = Path(td) / "t.c", Path(td) / "t"
        src.write_text(TEST, encoding="utf-8")
        subprocess.run([args.cc, "-std=gnu11", "-O2", "-Wall", "-I", str(ROOT / "host"), str(src), "-o", str(exe)], check=True)
        subprocess.run([str(exe), str(Path(td) / "longshot_env_menu.txt")], check=True)
    menu = (ROOT / "gpu/vk/vk_menu.cpp").read_text(encoding="utf-8")
    table = menu[menu.index("void env_line_over(const int* value) {"):]
    table = table[:table.index("\n#else")]
    named = dict((name, row) for row, name in re.findall(r'\{&opts\.(\w+), "(\w+)"\}', table))
    init = menu[menu.index("RX_VK_FRAMEGEN_MULT\")) env_override"):menu.index("restart_init();   // (what this run started with")]
    held = {name for name in re.findall(r"^#([A-Z0-9_]+)=", (ROOT / "ps5/settings/longshot_env.txt").read_text(encoding="utf-8"), re.M)
            if 'getenv("%s")' % name in init or 'line_row("%s"' % name in init}
    assert {"HOS_OUTPUT_RES", "HOS_DYNRES", "RX_VK_UPSCALE", "RX_VK_SHARPNESS", "HOS_FPS_MAX", "RX_VK_ANISO", "RX_VK_GRASS_DISTANCE"} <= held, held
    assert held <= set(named), "a row the settings file holds has no line to go over: %s" % (held - set(named))
    main_c = (ROOT / "host/hos_main.c").read_text(encoding="utf-8")
    assert "if (!any && menu_over(s, eq + 1))" in main_c, "the file's lines are set over the menu's choice again"
    print("test_ps5_env_menu: OK (%d rows of the settings file)" % len(held))


if __name__ == "__main__":
    main()
