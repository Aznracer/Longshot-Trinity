#!/usr/bin/env python3
"""The game stops itself at the 97th text flag changed in one frame. Leaving the Trial of the Hero puts the whole pouch back in
one (PC Longshot #4640): game/oot_sites.c hos_site_flags_text_set_up makes the list long enough, and leaves what is no length."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MAIN = r"""
#include <stdint.h>
#include <stdio.h>
typedef struct { uint64_t x[31]; } Ctx;
#define A64_NOESC
%s
int main(void) {
    const struct { uint64_t asked, got; } t[] = {{96, 640}, {5000, 5000}, {0, 0}, {0xffffffffu, 0xffffffffu}, {640, 640}};
    int bad = 0;
    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        Ctx c = {{1, 2, 3, t[i].asked, t[i].asked, 6}};
        bad += hos_site_flags_text_set_up(&c) != 0 || c.x[3] != t[i].got || c.x[4] != t[i].got || c.x[2] != 3 || c.x[5] != 6;
    }
    /* (183 kinds of thing in the pouch, three changes each at the most) */
    Ctx c = {{0, 0, 0, 96, 96}};
    hos_site_flags_text_set_up(&c);
    return bad || c.x[3] < 183 * 3;
}
"""


def main():
    src = (ROOT / "game" / "oot_sites.c").read_text(encoding="utf-8")
    at = src.index("int hos_site_flags_text_set_up(")
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.c"
        c.write_text(MAIN % src[at:src.index("\n}\n", at) + 3])
        subprocess.run(["cc", "-Wall", "-Werror", "-o", d + "/t", str(c)], check=True)
        if subprocess.run([d + "/t"]).returncode:
            raise SystemExit("FAIL: the text flags' list is not as long as a whole pouch needs")
    if 'HOS_SITE_ENGINE(flags_textSetUp, "flags.textSetUp", hos_site_flags_text_set_up)' not in (ROOT / "game" / "sites.def").read_text(encoding="utf-8"):
        raise SystemExit("FAIL: the site has no callback")
    print("PASS: a frame's text changes have room for a whole pouch")


if __name__ == "__main__":
    sys.exit(main())
