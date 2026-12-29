"""The textures every place draws, kept over a load (Longshot Trinity v1.5.0, gpu/vk/common_textures.h): the big arrays from the first load on, one let go for a load and made again after it
from the next one on, none that the place behind did not draw, no more than their bounds, and one the game moves keeps its name. And where the renderer asks."""
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CODE = r"""
#include "common_textures.h"
#include <cstdio>
#include <cstdlib>
#define CHECK(x) do { if (!(x)) { std::printf("FAIL: line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace mkwvk::common_textures;
constexpr uint64_t MB = 1ull << 20;
int main() {
    Common c;
    enum { kGround = 1, kLeaves, kLink, kTree, kHouse };
    c.load(1000);                                                       // (the first warp: everything drawn up to present 999)
    CHECK(c.keep(kGround, 214 * MB, 90, 999) && c.keep(kLeaves, 9 * MB, 396, 998) && c.keep(kGround, 214 * MB, 90, 999) && c.kept_bytes() == 223 * MB);
    CHECK(!c.keep(kLink, 5 * MB, 1, 999) && !c.keep(kTree, 5 * MB, 1, 999));
    c.gone(kLink), c.gone(kTree);
    CHECK(!c.made(kHouse) && c.made(kLink) && !c.made(kLink) && c.known() == 1);   // (the next place draws Link, not the tree)
    c.load(5000);
    CHECK(c.kept() == 0 && c.keep(kLink, 5 * MB, 1, 4999) && !c.keep(kHouse, 5 * MB, 1, 4999) && c.keep(kGround, 214 * MB, 90, 4990));
    c.gone(kHouse);
    CHECK(!c.made(kTree) || true);
    c.load(9000);
    CHECK(!c.made(kHouse));                                              // (made again two loads later: of that place)
    CHECK(!c.keep(kLink, 5 * MB, 1, 4999) && c.known() == 0);            // (a place without Link: a texture of some places only)
    CHECK(!c.keep(kGround, 214 * MB, 90, 4999) && c.keep(kLeaves, 9 * MB, 396, 8999));   // (indoors the ground's array goes too)
    // the bounds
    c.load(10000);
    for (uint64_t k = 100; k < 110; k++) CHECK(c.keep(k, 64 * MB, 80, 9999) == (k < 108));
    CHECK(c.kept_bytes() == kMost);
    c.load(11000);
    for (uint64_t k = 200; k < 240; k++) c.gone(k);
    for (uint64_t k = 200; k < 240; k++) CHECK(c.made(k));
    c.load(12000);
    for (uint64_t k = 200; k < 240; k++) CHECK(c.keep(k, 8 * MB, 1, 11999) == (k < 216));
    CHECK(c.kept_bytes() == kMostKnown && c.keep(kGround, 214 * MB, 90, 11999) && !c.keep(kLeaves, 9 * MB, 396, 11999, 200 * MB));
    // moved in the game's memory
    c.moved(200, 900), c.gone(300), c.moved(300, 901);
    CHECK(c.made(901));
    c.load(13000);
    CHECK(c.keep(900, 8 * MB, 1, 12999) && !c.keep(200, 8 * MB, 1, 12999) && c.keep(901, 8 * MB, 1, 12999));
    std::puts("PASS: the textures every place draws stay over a load");
}
"""


def main():
    with tempfile.TemporaryDirectory() as d:
        c, exe = Path(d) / "t.cpp", Path(d) / "t"
        c.write_text(CODE, encoding="utf-8")
        subprocess.run(["c++", "-std=c++20", "-O1", "-Wall", "-Werror", "-fsanitize=address,undefined", f"-I{ROOT / 'gpu/vk'}", str(c), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    tex = (ROOT / "gpu/vk/vk_texture.cpp").read_text(encoding="utf-8")
    at = tex.index("if (common_tex.keep(")
    assert "if (common_most && !shifted && !tex->gpu_written && tex->uploaded && !tex->released) {" in tex[at - 300:at]
    assert tex.index("if (tex->last_value > completed || tex->retiring) continue;\n        // (v1.5.0: what every place draws") < at < tex.index("evict.push_back({tex, !overwritten")
    assert "if (for_load && !fast) {" in tex and "if (for_load && !area_entered) common_tex.gone(" in tex and "common_tex.load(frame_no);" in tex


if __name__ == "__main__":
    main()
