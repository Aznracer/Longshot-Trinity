"""host/ps5/preset_start.h: which Quality preset a PS5 Pro starts with, and the size of its picture. Compiled and run.

A first start and a file from before v1.5.0: native 4K, or the 1440p of before for who had HDR or Frame generation on.
A file on what v1.5.0 came with moves on to native 4K, unless either is on. Every other preset keeps its rows and gets its
new number, and a file of v2.0.0's own is taken as it is. The host and the menu ask the same function.

    python -I -B tests/test_ps5_preset_start.py [--cc gcc]
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

RUN_ALL_ARGS = ["--cc", "{cc}"]
ROOT = Path(__file__).resolve().parents[1]
TEST = r"""
#include "ps5/preset_start.h"
static int failed;
#define CHECK(x) do { if (!(x)) printf("FAIL %d: %s\n", __LINE__, #x), failed = 1; } while (0)
static PresetStart of(const char *path, const char *text) {
    PresetStart s;
    remove(path);
    if (text) { FILE *f = fopen(path, "w"); fputs(text, f); fclose(f); }
    preset_start_read(&s, path);
    return s;
}
/* text's file: the preset started with, and the size of its rows (0: the file's own) */
static void start(const char *path, const char *text, int lines, int number, unsigned width, int line) {
    const PresetStart s = of(path, text);
    uint32_t w = 0, h = 0;
    const int rows = preset_start_rows(&s, lines, &w, &h), got = preset_start_number(&s, lines);
    if (got != number || rows != (width != 0) || w != width || h != width * 9 / 16) printf("FAIL %d: preset %d, rows %d of %ux%u\n", line, got, rows, w, h), failed = 1;
}
#define START(text, lines, number, width) start(argv[1], text, lines, number, width, __LINE__)
int main(int argc, char **argv) {
    CHECK(argc == 2);
    START(NULL, 0, 1, 3840);                                                           /* (a first start) */
    START("compile_shaders=1\n", 0, 1, 3840);
    START("quality_preset=0\nframe_generation=0\nhdr=0\noutput_res=1920x1080\n", 0, 1, 3840);   /* (before v1.5.0, by longshot_env.txt's new file) */
    START("quality_preset=3\nframe_generation=2\nhdr=0\n", 0, 0, 2560);              /* (and with Frame generation at 2x) */
    START("quality_preset=3\nframe_generation=1\nhdr=1\n", 0, 2, 2560);
    START("quality_preset=3\nframe_generation=0\nhdr=0\n", 1, 0, 0);                 /* (with the old lines still in it: as it was seen) */
    START("ps5_presets=1\nquality_preset=1\nframe_generation=0\nhdr=0\n", 0, 1, 3840);   /* (what v1.5.0 came with: what Trinity comes with now) */
    START("ps5_presets=1\nquality_preset=1\nframe_generation=1\nhdr=2\n", 0, 2, 0);
    START("ps5_presets=1\nquality_preset=1\nframe_generation=0\nhdr=1\n", 0, 0, 0);
    START("ps5_presets=1\nquality_preset=1\nframe_generation=3\nhdr=0\n", 0, 0, 0);
    START("ps5_presets=1\nquality_preset=5\nframe_generation=0\nhdr=0\n", 0, 1, 0);      /* (4K native, no AA: the rows are its) */
    START("ps5_presets=1\nquality_preset=5\nframe_generation=2\nhdr=0\n", 0, 0, 0);
    START("ps5_presets=1\nquality_preset=0\nframe_generation=0\nhdr=0\n", 0, 0, 0);
    for (int p = 2; p <= 4; p++) {
        char text[64];
        snprintf(text, sizeof text, "quality_preset=%d\r\nhdr=1\r\nps5_presets=1\r\n", p);
        START(text, 0, p + 1, 0);
    }
    START("ps5_presets=1\nquality_preset=6\n", 0, 6, 0);
    for (int p = 0; p <= 6; p++) {
        char text[64];
        snprintf(text, sizeof text, "ps5_presets=2\nquality_preset=%d\nhdr=1\nframe_generation=2\n", p);
        START(text, p & 1, p, 0);
    }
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
        subprocess.run([args.cc, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter", "-I", str(ROOT / "host"), str(src), "-o", str(exe)], check=True)
        subprocess.run([str(exe), str(Path(td) / "options.ini")], check=True)
    # (the host's size and the menu's rows go by the same rule, and the file says which list its number is of)
    applet, menu = ((ROOT / f).read_text(encoding="utf-8") for f in ("host/nn_applet.c", "gpu/vk/vk_menu.cpp"))
    assert "!preset_start_rows(&start, env_menu_has_rows(env_text), &start_w, &start_h)" in applet and "output_w = 2560, output_h = 1440;" in applet
    assert menu.count("preset_start_rows(&start,") == 2 and 'fprintf(f, "ps5_presets=%d\\n", (int)PRESET_LIST);' in menu
    print("test_ps5_preset_start: OK")


if __name__ == "__main__":
    main()
