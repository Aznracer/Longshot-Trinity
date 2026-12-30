#!/usr/bin/env python3
"""The area behind let go as a load begins (Longshot Trinity v0.8.65): gpu/vk/vk_draw.cpp keeps where a run of quiet presents began
(area_quiet_from, from pipe_areas.h's AreaDetector), and gpu/vk/vk_texture.cpp's eviction, in a quiet run of 4 presents and more,
lets go of the textures not used since it began once free memory is under RX_VK_LOAD_RELEASE_MB (1024) and RX_VK_LOAD_RELEASE_FALL_MB
(48) of it was taken since, or (v0.8.97) under RX_VK_LOAD_ROOM_MB (2560) and four times that was taken, or the next area's textures come in
after it (area_arriving_from), once a run and at once (not behind the 30 presents between memory-short releases); and a memory-short
release in a quiet run takes those not used since it began, when that is later than 60 presents back.

The quiet run's first present checked by compiling the detector with vk_draw.cpp's own formula over draws in and out of quiet
runs; the rest read in the source."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"


def main():
    bad = []
    draw = (VK / "vk_draw.cpp").read_text()
    m = re.search(r"area_quiet_at\.store\((.*?),\s*std::memory_order_release\);", draw, re.S)
    if not m:
        print("test_ps5_load_release: vk_draw.cpp does not keep where the quiet run began")
        return 1
    formula = m.group(1)
    if draw.index("areas.present(st_draws") > draw.index("area_quiet_at.store("):
        bad.append("the quiet run's start kept before the present is counted")
    harness = r'''
#include <cstdint>
#include <cstdio>
#include "pipe_areas.h"
int main() {
    pipe_areas::AreaDetector areas;
    // presents 1..: 20 of a scene, 12 quiet (a fade and a load), 30 of a scene, 2 quiet (a cut), 10 of a scene
    int bad = 0;
    int64_t draws = 0, made = 0;
    for (uint64_t now = 1; now <= 74; now++) {
        const bool quiet = (now >= 21 && now <= 32) || (now >= 63 && now <= 64);
        draws += quiet ? 39 : 2000;
        made += now >= 34 && now <= 40 ? 6 : 0;   // (the area's textures, from its second present on: 32 of them by the 39th)
        areas.present(draws, made, (int64_t)now * 70);   // (12 quiet ones: 0.8 s, a load's black screen)
        const bool come = areas.arriving(made), want_come = now >= 39 && now <= 62 && now < 33 + 60;
        if (come != want_come) printf("present %llu: an area arriving %d, want %d\n", (unsigned long long)now, come, want_come), bad++;
        const uint64_t got = FORMULA;
        const uint64_t want = now >= 21 && now <= 32 ? 21 : now >= 63 && now <= 64 ? 63 : 0;
        if (got != want) printf("present %llu: quiet from %llu, want %llu\n", (unsigned long long)now, (unsigned long long)got,
                                (unsigned long long)want), bad++;
    }
    printf(bad ? "FAILED\n" : "ok\n");
    return bad != 0;
}
'''.replace("FORMULA", formula)
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.cpp"
        c.write_text(harness)
        exe = Path(d) / "t"
        r = subprocess.run(["c++", "-std=c++17", "-O1", "-I", str(VK), "-o", str(exe), str(c)], capture_output=True, text=True)
        if r.returncode:
            print(r.stderr[-2000:])
            bad.append("the harness did not build")
        else:
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            sys.stdout.write(r.stdout)
            if r.returncode:
                bad.append("the quiet run's first present is not what vk_draw.cpp keeps")

    tex = (VK / "vk_texture.cpp").read_text()
    i = tex.index("const uint64_t quiet_at = area_quiet_from();")
    block = tex[i:tex.index("const uint64_t at = area_entered_frame();", i)]
    needs = [
        ("frame_no >= quiet_at + 4 ? quiet_at : 0", "a quiet run of 4 presents at least"),
        ("RX_VK_LOAD_RELEASE_MB", "the free memory's line"), (": 1024) << 20", "1024 MiB by default"),
        ("RX_VK_LOAD_RELEASE_FALL_MB", "the fall's switch"), (": 48) << 20", "48 MiB by default"),
        ("if (run_from != seen) seen = run_from, room_at = room;", "the free memory at the run's start"),
        ("RX_VK_LOAD_ROOM_MB", "the line before a load"), (": 2560) << 20", "2560 MiB by default"),
        ("const uint64_t run_from = quiet_from ? quiet_from : area_arriving_from();", "the quiet run, or the one before an area coming in"),
        ("asked_for != run_from && ((quiet_from && room < line && taken >= fall) || (room < ahead && (!quiet_from || ahead_black.on || taken >= fall * (room < (1792ull << 20) ? 2 : 4))))", "the load's test, once a run"),
        ("load_now || fast_now || (ps5_short_asked.load(std::memory_order_relaxed) && fast_release::due(frame_no, short_at, false))",
         "a load's release at once, not behind the 30 presents"),
        ("const uint64_t since = fast_release::since(frame_no, load_now ? run_from : quiet_from, fast);", "the later of the two (fast_release.h)"),
        ("return since;", "the release by since"),
    ]
    for text, what in needs:
        if text not in block:
            bad.append("vk_texture.cpp: " + what)
    if tex.rfind("#ifdef __PROSPERO__", 0, i) < tex.rfind("#endif", 0, i):
        bad.append("vk_texture.cpp: the load's release outside the console's build")
    if bad:
        for b in bad:
            print("test_ps5_load_release:", b)
        return 1
    print("test_ps5_load_release: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
