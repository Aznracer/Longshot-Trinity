"""gpu/vk/menu/preset_ps5.h: the console's Quality presets. Compiled and run.

The first is what ps5/settings/longshot_env.txt sets (the way back to what Trinity comes with), every size is one the game
takes as it is (each side a multiple of 8, 16:9), the row steps through Custom, the five and Auto both ways, and no name is
a PC's amount of memory.

    python -I -B tests/test_ps5_presets.py [--cxx g++]
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

RUN_ALL_ARGS = ["--cxx", "{cxx}"]
ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include "vk/menu/preset_ps5.h"
#include "../host/ps5/env_menu.h"
#include "../host/ps5/preset_start.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
static int failed;
#define CHECK(x) do { if (!(x)) printf("FAIL %d: %s\n", __LINE__, #x), failed = 1; } while (0)
int main() {
    using namespace ps5_preset;
    const Rows& pro = *rows_of(1);
    char size[24];
    snprintf(size, sizeof size, "%ux%u", pro.w, pro.h);
    CHECK(!strcmp(size, HOS_OUTPUT_RES) && !strcmp("0", HOS_DYNRES) && pro.resolution == 1);
    CHECK(pro.upscale == atoi(RX_VK_UPSCALE) && pro.sharpness == atoi(RX_VK_SHARPNESS) && pro.anisotropy == env_menu_aniso_row(atoi(RX_VK_ANISO)));
    CHECK(pro.grass == env_menu_grass_row(atof(RX_VK_GRASS_DISTANCE)) && env_menu_fps_row(atoi(HOS_FPS_MAX)) == 0);
    for (int p = kFirst; p <= kLast; p++) {
        const Rows& r = *rows_of(p);
        CHECK(r.w % 8 == 0 && r.h % 8 == 0 && r.w * 9 == r.h * 16 && r.sharpness >= 0 && r.sharpness <= 100);
        CHECK(!strstr(r.name, "GB") && !strstr(r.hint, "PC") && strlen(r.name) < 24);
    }
    CHECK(!rows_of(0) && !rows_of(6) && !rows_of(7));
    /* what Trinity comes with: native 4K, nothing scaled, no upscaler, HDR and Frame generation off */
    CHECK(pro.w == 3840 && pro.h == 2160 && pro.resolution == 1 && pro.upscaler == 6 && pro.framegen == 0 && pro.hdr == 0 && !pro.sharpness);
    /* the 1440p one: v1.5.0's shipped rows, and Frame generation on Auto */
    const Rows& fg = *rows_of(PRESET_120);
    CHECK(fg.w == 2560 && fg.h == 1440 && fg.resolution == 1 && !fg.upscaler && fg.upscale == 3 && fg.sharpness == 70 && fg.anisotropy == 4 && fg.framegen == 1 && fg.hdr == -1);
    /* a base PS5's, as it was: nothing of its Frame generation or HDR changed */
    const Rows& base = *rows_of(3);
    CHECK(!strcmp(base.name, "PS5") && base.w == 1920 && base.h == 1080 && !base.resolution && !base.upscaler && base.framegen == -1 && base.hdr == -1);
    CHECK(sets_framegen(1) && sets_hdr(1) && sets_framegen(2) && !sets_hdr(2) && !sets_framegen(3) && !sets_framegen(0) && !sets_hdr(6));
    int at = 0, seen = 0;
    for (; at != 6 && seen < 9; seen++) at = step(at, 1, 6);
    CHECK(seen == 6);
    for (; at != 0 && seen < 20; seen++) at = step(at, -1, 6);
    CHECK(seen == 12 && step(6, 1, 6) == 7 && step(0, -1, 6) == -1);   /* (past the ends: the row goes round) */
    /* a PS5 Pro's row has no Auto: round and round through Custom and the five, and out of a file's Auto */
    for (int k = 0, now = 0; k < 12; k++) { now = step(now, 1, 6, false); CHECK(now == (k + 1) % 6); }
    for (int k = 0, now = 0; k < 12; k++) { now = step(now, -1, 6, false); CHECK(now == 5 - k % 6); }
    CHECK(step(6, 1, 6, false) == 0 && step(6, -1, 6, false) == kLast);
    return failed;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX", "g++"))
    args = parser.parse_args()
    defines = ['-D%s="%s"' % line for line in re.findall(r"^#([A-Z0-9_]+)=(\S+)$", (ROOT / "ps5/settings/longshot_env.txt").read_text(encoding="utf-8"), re.M)]
    with tempfile.TemporaryDirectory() as td:
        src, exe = Path(td) / "t.cpp", Path(td) / "t"
        src.write_text(TEST, encoding="utf-8")
        subprocess.run([args.cxx, "-std=c++20", "-Wall", "-I", str(ROOT / "gpu"), *defines, str(src), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    # each sets the Upscaler too, before the Render resolution that goes by it
    code = (ROOT / "gpu/vk/menu/preset_ps5.cpp").read_text(encoding="utf-8")
    assert code.index("opts.dlss = c->upscaler, opts.upscaler_auto = 0;") < code.index("snap_render(upscaler()")
    assert "step(*r.value, dir, kAutoPreset, platform_is_pro() != 1)" in (ROOT / "gpu/vk/vk_menu.cpp").read_text(encoding="utf-8")
    print("test_ps5_presets: OK")


if __name__ == "__main__":
    main()
