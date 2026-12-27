#!/usr/bin/env python3
"""A large image the map before drew goes once Link is on another map (Longshot Trinity v1.4.3, gpu/vk/map_left.h, vk_texture.cpp, game/oot_tools.c).

The rule over what three runs' logs said of the far shadows' 288 MB image: gone at once in Hyrule Field, which never touches it; kept in a map that draws it as
it loads, and through a cutscene, a respawn or a menu on the same map. And that the renderer hears the map's name, runs a pass for it, and takes one image alone."""
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu" / "vk"
MAIN = r"""
#include <cstdio>
#include "map_left.h"
using namespace mkwvk::map_left;
static int bad;
#define CHECK(c) do { if (!(c)) printf("line %d: %s\n", __LINE__, #c), bad++; } while (0)
int main() {
    constexpr uint64_t M = 1ull << 20, S = 288 * M;
    const char field[] = "HyruleField_Adult", kokiri[] = "KokiriForest_Adult";
    CHECK(other(field, kokiri) && other("", field) && !other(field, field));
    CHECK(!other("KokiriForest_Adult (adult)", "KokiriForest_Adult (child)") && other("KokiriForest_Adult", "KokiriForest"));
    // (v1.3.3: Kakariko's last use at 25433, Hyrule Field's name about 25550; it stayed until past 25800)
    CHECK(wait(field) == 0 && behind(S, 25433, 25550));
    // (the Graveyard: its textures from 17489 on, the image drawn at 17495, the name between; asked 24 presents after it)
    for (uint64_t told = 17485; told < 17500; told++) {
        CHECK(told + wait("Graveyard_Adult") > 17495);
        CHECK(!behind(S, 17495, told));
    }
    CHECK(wait(kokiri) == 24 && !behind(S, 33885, 33880));
    // (drawn by the new map up to half a second before its name was read: not the map before's)
    CHECK(!behind(S, 1000, 1000) && !behind(S, 1000, 1030) && !behind(S, 1000, 1040) && behind(S, 1000, 1041));
    CHECK(!behind(255 * M, 0, 5000) && behind(256 * M, 0, 5000));
    return bad != 0;
}
"""


def main():
    bad = []
    with tempfile.TemporaryDirectory() as d:
        c = Path(d) / "t.cpp"
        c.write_text(MAIN)
        exe = Path(d) / "t"
        subprocess.run(["c++", "-std=c++17", "-Wall", "-Werror", "-I", str(VK), "-o", str(exe), str(c)], check=True)
        r = subprocess.run([str(exe)], capture_output=True, text=True)
        if r.returncode:
            print(r.stdout)
            bad.append("map_left.h")
    tex = (VK / "vk_texture.cpp").read_text(encoding="utf-8")
    hook = tex[tex.index('extern "C" void rx_vk_map(const char* map) {'):]
    hook = hook[:hook.index("\n}\n")]
    if not hook.index("map_left::other(map, was)") < hook.index("if (first || !map[0]) return;") < hook.index("map_wait.store(") < hook.index("map_told.fetch_add("):
        bad.append("the name: another map's alone, not the first after the title, how long to wait before it is told")
    frame = tex[tex.index("void texture_frame(uint64_t completed) {"):]
    due = frame.index("const bool map_now = map_due && frame_no >= map_due;")
    gate = frame.index("if (!dead_targets::pass_due(frame_no) && !fast_now && !map_now) {")
    if not frame.index("map_heard = told, map_at = frame_no") < due < frame.index("if (map_now) map_due = 0;") < gate:
        bad.append("one pass a map, on the present it is due")
    if "if (no_evict || (sweep && frame_no % dead_every && !map_now)) return;" not in frame:
        bad.append("a pass within the budget goes on for it")
    pick = frame[frame.index("Texture* left_behind = nullptr;"):]
    pick = pick[:pick.index("total_bytes can have drifted below")]
    for need, what in (("tex->gpu_written && !tex->sparse && !tex->retiring && tex->last_value <= completed", "only what the GPU drew and is done with"),
                       ("map_left::behind(tex->bytes, last, map_at)", "by the rule"), ("evict.push_back({left_behind, false, false, false});", "not written back: its size is past that"),
                       ("pending_bytes += left_behind->bytes + left_behind->pad;", "its bytes counted"), ("if (tex == left_behind) continue;", "not chosen twice")):
        if need not in pick:
            bad.append(what)
    game = (ROOT / "game" / "oot_tools.c").read_text(encoding="utf-8")
    at = game.index('hos_log("map: %s", line)')
    if "rx_vk_map(map);" not in game[at:at + 500] or "#ifdef __PROSPERO__" not in game[at:at + 500]:
        bad.append("the game's name of the map does not reach the renderer")
    for b in bad:
        print("FAIL:", b)
    if not bad:
        print("PASS: the map before's large image goes once Link is on another map, and no other map's or image")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
